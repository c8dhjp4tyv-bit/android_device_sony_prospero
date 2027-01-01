/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */
#include "ProsperoEncoderComponent.h"
#include "prospero_encoder.h"

#include <C2Config.h>
#include <Codec2BufferUtils.h>
#include <Codec2Mapper.h>
#include <SimpleC2Component.h>
#include <SimpleC2Interface.h>
#include <dlfcn.h>
#include <log/log.h>
#include <system/graphics.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cmath>
#include <cstring>
#include <iterator>
#include <optional>
#include <unordered_set>
#include <vector>

namespace android {
namespace {

constexpr size_t kMaxPending = 8;
std::atomic_bool gAvcInUse{false};
std::atomic_bool gHevcInUse{false};

struct Level {
    C2Config::level_t c2;
    int idc;
    uint32_t maxPicture;
    uint32_t maxRate;
    uint32_t maxKbps;
};

// Annex A limits. AVC counts macroblocks; HEVC Main tier counts luma samples.
constexpr Level kAvcLevels[] = {
        {LEVEL_AVC_1, 10, 99, 1485, 64},          {LEVEL_AVC_1_1, 11, 396, 3000, 192},
        {LEVEL_AVC_1_2, 12, 396, 6000, 384},      {LEVEL_AVC_1_3, 13, 396, 11880, 768},
        {LEVEL_AVC_2, 20, 396, 11880, 2000},      {LEVEL_AVC_2_1, 21, 792, 19800, 4000},
        {LEVEL_AVC_2_2, 22, 1620, 20250, 4000},   {LEVEL_AVC_3, 30, 1620, 40500, 10000},
        {LEVEL_AVC_3_1, 31, 3600, 108000, 14000}, {LEVEL_AVC_3_2, 32, 5120, 216000, 20000},
        {LEVEL_AVC_4, 40, 8192, 245760, 20000},   {LEVEL_AVC_4_1, 41, 8192, 245760, 50000},
};
constexpr Level kHevcLevels[] = {
        {LEVEL_HEVC_MAIN_1, 30, 36864, 552960, 128},
        {LEVEL_HEVC_MAIN_2, 60, 122880, 3686400, 1500},
        {LEVEL_HEVC_MAIN_2_1, 63, 245760, 7372800, 3000},
        {LEVEL_HEVC_MAIN_3, 90, 552960, 16588800, 6000},
        {LEVEL_HEVC_MAIN_3_1, 93, 983040, 33177600, 10000},
        {LEVEL_HEVC_MAIN_4, 120, 2228224, 66846720, 12000},
        {LEVEL_HEVC_MAIN_4_1, 123, 2228224, 133693440, 20000},
};

template <size_t N>
std::vector<uint32_t> levelValues(const Level (&levels)[N]) {
    std::vector<uint32_t> result;
    for (const Level& level : levels) result.push_back(level.c2);
    return result;
}

uint32_t levelBitrate(const Level& level, C2Config::profile_t profile) {
    return level.maxKbps * (profile == PROFILE_AVC_HIGH ? 1250 : 1000);
}

const char* nameFor(bool hevc) {
    return hevc ? kProsperoHevcEncoderName : kProsperoAvcEncoderName;
}

class EncoderBackend {
  public:
    EncoderBackend() : handle_(dlopen("libprospero_encoder.so", RTLD_NOW | RTLD_LOCAL)) {
        if (!handle_) {
            ALOGE("Could not load Prospero encoder backend: %s", dlerror());
            return;
        }
        open = symbol<decltype(open)>("prospero_encoder_open");
        configure = symbol<decltype(configure)>("prospero_encoder_configure");
        close = symbol<decltype(close)>("prospero_encoder_close");
        send = symbol<decltype(send)>("prospero_encoder_send");
        receive = symbol<decltype(receive)>("prospero_encoder_receive");
        headers = symbol<decltype(headers)>("prospero_encoder_headers");
    }

    ~EncoderBackend() {
        if (handle_) dlclose(handle_);
    }

    EncoderBackend(const EncoderBackend&) = delete;
    EncoderBackend& operator=(const EncoderBackend&) = delete;

    bool available() const { return open && configure && close && send && receive && headers; }

    decltype(&prospero_encoder_open) open = nullptr;
    decltype(&prospero_encoder_configure) configure = nullptr;
    decltype(&prospero_encoder_close) close = nullptr;
    decltype(&prospero_encoder_send) send = nullptr;
    decltype(&prospero_encoder_receive) receive = nullptr;
    decltype(&prospero_encoder_headers) headers = nullptr;

  private:
    template <typename T>
    T symbol(const char* name) const {
        return reinterpret_cast<T>(dlsym(handle_, name));
    }

    void* const handle_;
};

const EncoderBackend& backend() {
    // Only reached while processing video, never via a component or interface factory.
    static const EncoderBackend instance;
    return instance;
}

class EncoderParams final : public SimpleInterface<void>::BaseParams {
  public:
    EncoderParams(bool hevc, const std::shared_ptr<C2ReflectorHelper>& reflector)
        : BaseParams(reflector, nameFor(hevc), C2Component::KIND_ENCODER, C2Component::DOMAIN_VIDEO,
                     hevc ? "video/hevc" : "video/avc"),
          hevc_(hevc) {
        setDerivedInstance(this);
        noPrivateBuffers();
        noInputReferences();
        noOutputReferences();
        noInputLatency();
        noOutputLatency();
        noTimeStretch();

        addParameter(DefineParam(usage_, C2_PARAMKEY_INPUT_STREAM_USAGE)
                             .withConstValue(new C2StreamUsageTuning::input(
                                     0u, uint64_t{C2MemoryUsage::CPU_READ} |
                                                 C2AndroidMemoryUsage::HW_CODEC_READ))
                             .build());
        addParameter(DefineParam(attributes_, C2_PARAMKEY_COMPONENT_ATTRIBUTES)
                             .withConstValue(new C2ComponentAttributesSetting(
                                     C2Component::ATTRIB_IS_TEMPORAL))
                             .build());
        addParameter(
                DefineParam(pixelFormat_, C2_PARAMKEY_PIXEL_FORMAT)
                        .withDefault(new C2StreamPixelFormatInfo::input(
                                0u, HAL_PIXEL_FORMAT_YCBCR_420_888))
                        .withFields({C2F(pixelFormat_, value)
                                             .oneOf({HAL_PIXEL_FORMAT_YCBCR_420_888,
                                                     HAL_PIXEL_FORMAT_IMPLEMENTATION_DEFINED})})
                        .withSetter(Setter<decltype(*pixelFormat_)>::StrictValueWithNoDeps)
                        .build());
        const uint32_t minWidth = hevc ? 144 : 128;
        addParameter(
                DefineParam(size_, C2_PARAMKEY_PICTURE_SIZE)
                        .withDefault(new C2StreamPictureSizeInfo::input(0u, 320, 240))
                        .withFields(
                                {C2F(size_, width).inRange(minWidth, PROSPERO_ENCODE_MAX_WIDTH, 2),
                                 C2F(size_, height).inRange(128, PROSPERO_ENCODE_MAX_HEIGHT, 2)})
                        .withSetter(SizeSetter)
                        .build());
        addParameter(
                DefineParam(frameRate_, C2_PARAMKEY_FRAME_RATE)
                        .withDefault(new C2StreamFrameRateInfo::output(0u, PROSPERO_ENCODE_MAX_FPS))
                        .withFields({C2F(frameRate_, value).inRange(1., PROSPERO_ENCODE_MAX_FPS)})
                        .withSetter(Setter<decltype(*frameRate_)>::StrictValueWithNoDeps)
                        .build());
        addParameter(
                DefineParam(bitrateMode_, C2_PARAMKEY_BITRATE_MODE)
                        .withDefault(new C2StreamBitrateModeTuning::output(0u, BITRATE_VARIABLE))
                        .withFields(
                                {C2F(bitrateMode_, value).oneOf({BITRATE_VARIABLE, BITRATE_CONST})})
                        .withSetter(Setter<decltype(*bitrateMode_)>::StrictValueWithNoDeps)
                        .build());
        addParameter(DefineParam(bitrate_, C2_PARAMKEY_BITRATE)
                             .withDefault(new C2StreamBitrateInfo::output(0u, 1000000))
                             .withFields({C2F(bitrate_, value)
                                                  .inRange(PROSPERO_ENCODE_MIN_BITRATE,
                                                           PROSPERO_ENCODE_MAX_BITRATE)})
                             .withSetter(Setter<decltype(*bitrate_)>::StrictValueWithNoDeps)
                             .build());
        const std::vector<uint32_t> profiles =
                hevc ? std::vector<uint32_t>{PROFILE_HEVC_MAIN}
                     : std::vector<uint32_t>{PROFILE_AVC_CONSTRAINED_BASELINE, PROFILE_AVC_BASELINE,
                                             PROFILE_AVC_MAIN, PROFILE_AVC_HIGH};
        addParameter(
                DefineParam(profileLevel_, C2_PARAMKEY_PROFILE_LEVEL)
                        .withDefault(new C2StreamProfileLevelInfo::output(
                                0u, hevc ? PROFILE_HEVC_MAIN : PROFILE_AVC_CONSTRAINED_BASELINE,
                                hevc ? LEVEL_HEVC_MAIN_4_1 : LEVEL_AVC_4_1))
                        .withFields({C2F(profileLevel_, profile).oneOf(profiles),
                                     C2F(profileLevel_, level)
                                             .oneOf(hevc ? levelValues(kHevcLevels)
                                                         : levelValues(kAvcLevels))})
                        .withSetter(hevc ? HevcProfileLevelSetter : AvcProfileLevelSetter, size_,
                                    frameRate_, bitrate_)
                        .build());
        addParameter(DefineParam(syncRequest_, C2_PARAMKEY_REQUEST_SYNC_FRAME)
                             .withDefault(new C2StreamRequestSyncFrameTuning::output(0u, C2_FALSE))
                             .withFields({C2F(syncRequest_, value).oneOf({C2_FALSE, C2_TRUE})})
                             .withSetter(Setter<decltype(*syncRequest_)>::NonStrictValueWithNoDeps)
                             .build());
        addParameter(DefineParam(syncInterval_, C2_PARAMKEY_SYNC_FRAME_INTERVAL)
                             .withDefault(new C2StreamSyncFrameIntervalTuning::output(0u, 1000000))
                             .withFields({C2F(syncInterval_, value).any()})
                             .withSetter(Setter<decltype(*syncInterval_)>::StrictValueWithNoDeps)
                             .build());
        addParameter(DefineParam(color_, C2_PARAMKEY_COLOR_ASPECTS)
                             .withDefault(new C2StreamColorAspectsInfo::input(
                                     0u, C2Color::RANGE_UNSPECIFIED, C2Color::PRIMARIES_UNSPECIFIED,
                                     C2Color::TRANSFER_UNSPECIFIED, C2Color::MATRIX_UNSPECIFIED))
                             .withFields({C2F(color_, range)
                                                  .inRange(C2Color::RANGE_UNSPECIFIED,
                                                           C2Color::RANGE_OTHER),
                                          C2F(color_, primaries)
                                                  .inRange(C2Color::PRIMARIES_UNSPECIFIED,
                                                           C2Color::PRIMARIES_OTHER),
                                          C2F(color_, transfer)
                                                  .inRange(C2Color::TRANSFER_UNSPECIFIED,
                                                           C2Color::TRANSFER_OTHER),
                                          C2F(color_, matrix)
                                                  .inRange(C2Color::MATRIX_UNSPECIFIED,
                                                           C2Color::MATRIX_OTHER)})
                             .withSetter(ColorSetter)
                             .build());
        addParameter(
                DefineParam(codedColor_, C2_PARAMKEY_VUI_COLOR_ASPECTS)
                        .withDefault(new C2StreamColorAspectsInfo::output(
                                0u, C2Color::RANGE_LIMITED, C2Color::PRIMARIES_UNSPECIFIED,
                                C2Color::TRANSFER_UNSPECIFIED, C2Color::MATRIX_UNSPECIFIED))
                        .withFields({C2F(codedColor_, range)
                                             .oneOf({C2Color::RANGE_LIMITED, C2Color::RANGE_FULL}),
                                     C2F(codedColor_, primaries)
                                             .inRange(C2Color::PRIMARIES_UNSPECIFIED,
                                                      C2Color::PRIMARIES_OTHER),
                                     C2F(codedColor_, transfer)
                                             .inRange(C2Color::TRANSFER_UNSPECIFIED,
                                                      C2Color::TRANSFER_OTHER),
                                     C2F(codedColor_, matrix)
                                             .inRange(C2Color::MATRIX_UNSPECIFIED,
                                                      C2Color::MATRIX_OTHER)})
                        .calculatedAs(CodedColorSetter, color_)
                        .build());
    }

    struct Settings {
        ProsperoEncodeConfig config;
        C2Color::matrix_t matrix;
        C2Color::range_t range;
        bool sync;
    };

    Settings snapshot() const {
        auto guard = lock();
        const auto levels = hevc_ ? kHevcLevels : kAvcLevels;
        const auto count = hevc_ ? std::size(kHevcLevels) : std::size(kAvcLevels);
        const auto* level = std::find_if(levels, levels + count, [&](const Level& candidate) {
            return candidate.c2 == profileLevel_->level;
        });
        if (level == levels + count) level = levels + count - 1;
        const auto profile = profileLevel_->profile;
        const uint32_t bitrate = bitrate_->value;
        const bool cbr = bitrateMode_->value == BITRATE_CONST;
        const uint32_t peak = cbr ? bitrate
                                  : std::min({bitrate + bitrate / 2, levelBitrate(*level, profile),
                                              static_cast<uint32_t>(PROSPERO_ENCODE_MAX_BITRATE)});
        const double frames = syncInterval_->value < 0
                                      ? PROSPERO_ENCODE_MAX_GOP
                                      : std::round(syncInterval_->value *
                                                   static_cast<double>(frameRate_->value) / 1e6);
        const int gop = static_cast<int>(std::clamp(frames, 1., double(PROSPERO_ENCODE_MAX_GOP)));
        ColorAspects aspects{};
        C2Mapper::map(codedColor_->primaries, &aspects.mPrimaries);
        C2Mapper::map(codedColor_->transfer, &aspects.mTransfer);
        C2Mapper::map(codedColor_->matrix, &aspects.mMatrixCoeffs);
        C2Mapper::map(codedColor_->range, &aspects.mRange);
        int32_t primaries, transfer, matrix;
        bool fullRange;
        ColorUtils::convertCodecColorAspectsToIsoAspects(aspects, &primaries, &transfer, &matrix,
                                                         &fullRange);
        return {{hevc_ ? PROSPERO_ENCODE_HEVC : PROSPERO_ENCODE_AVC, profileFor(profile),
                 level->idc, static_cast<int>(size_->width), static_cast<int>(size_->height),
                 frameRate_->value, static_cast<int>(bitrate), static_cast<int>(peak), cbr, gop,
                 primaries, transfer, matrix, fullRange},
                codedColor_->matrix,
                codedColor_->range,
                syncRequest_->value == C2_TRUE};
    }

  private:
    static ProsperoEncodeProfile profileFor(C2Config::profile_t profile) {
        switch (profile) {
            case PROFILE_HEVC_MAIN:
                return PROSPERO_ENCODE_HEVC_MAIN;
            case PROFILE_AVC_MAIN:
                return PROSPERO_ENCODE_AVC_MAIN;
            case PROFILE_AVC_HIGH:
                return PROSPERO_ENCODE_AVC_HIGH;
            case PROFILE_AVC_BASELINE:
                return PROSPERO_ENCODE_AVC_BASELINE;
            default:
                return PROSPERO_ENCODE_AVC_CONSTRAINED_BASELINE;
        }
    }

    static C2R SizeSetter(bool, const C2P<C2StreamPictureSizeInfo::input>& old,
                          C2P<C2StreamPictureSizeInfo::input>& me) {
        C2R result = C2R::Ok();
        if (!me.F(me.v.width).supportsAtAll(me.v.width)) {
            result = result.plus(C2SettingResultBuilder::BadValue(me.F(me.v.width)));
            me.set().width = old.v.width;
        }
        if (!me.F(me.v.height).supportsAtAll(me.v.height)) {
            result = result.plus(C2SettingResultBuilder::BadValue(me.F(me.v.height)));
            me.set().height = old.v.height;
        }
        return result;
    }

    static C2R ColorSetter(bool, C2P<C2StreamColorAspectsInfo::input>& me) {
        return me.F(me.v.range)
                .validatePossible(me.v.range)
                .plus(me.F(me.v.primaries).validatePossible(me.v.primaries))
                .plus(me.F(me.v.transfer).validatePossible(me.v.transfer))
                .plus(me.F(me.v.matrix).validatePossible(me.v.matrix));
    }

    static C2R CodedColorSetter(bool, C2P<C2StreamColorAspectsInfo::output>& me,
                                const C2P<C2StreamColorAspectsInfo::input>& input) {
        me.set().range =
                input.v.range == C2Color::RANGE_FULL ? C2Color::RANGE_FULL : C2Color::RANGE_LIMITED;
        me.set().matrix = input.v.matrix;
        me.set().primaries = input.v.primaries;
        me.set().transfer = input.v.transfer;
        return C2R::Ok();
    }

    using ProfileLevel = C2P<C2StreamProfileLevelInfo::output>;
    using Size = C2P<C2StreamPictureSizeInfo::input>;
    using Rate = C2P<C2StreamFrameRateInfo::output>;
    using Bitrate = C2P<C2StreamBitrateInfo::output>;

    static C2R AvcProfileLevelSetter(bool, ProfileLevel& me, const Size& size, const Rate& rate,
                                     const Bitrate& bitrate) {
        return SetLevel(kAvcLevels, PROSPERO_ENCODE_AVC, me, size, rate, bitrate);
    }
    static C2R HevcProfileLevelSetter(bool, ProfileLevel& me, const Size& size, const Rate& rate,
                                      const Bitrate& bitrate) {
        return SetLevel(kHevcLevels, PROSPERO_ENCODE_HEVC, me, size, rate, bitrate);
    }

    template <size_t N>
    static C2R SetLevel(const Level (&levels)[N], ProsperoEncodeCodec codec, ProfileLevel& me,
                        const Size& size, const Rate& rate, const Bitrate& bitrate) {
        if (!me.F(me.v.profile).supportsAtAll(me.v.profile)) {
            return C2SettingResultBuilder::BadValue(me.F(me.v.profile));
        }
        const uint32_t unit = codec == PROSPERO_ENCODE_AVC ? 16 : 1;
        const uint32_t w = prospero_encoder_coded_width(codec, size.v.width) / unit;
        const uint32_t h = prospero_encoder_coded_height(size.v.height) / unit;
        const auto fits = [&](const Level& level) {
            return w * h <= level.maxPicture && w * h * rate.v.value <= level.maxRate &&
                   w * w <= 8 * level.maxPicture && h * h <= 8 * level.maxPicture &&
                   bitrate.v.value <= levelBitrate(level, me.v.profile);
        };
        for (const auto& level : levels) {
            if (me.v.level == level.c2 && fits(level)) return C2R::Ok();
        }
        for (const auto& level : levels) {
            if (fits(level)) {
                me.set().level = level.c2;
                return C2R::Ok();
            }
        }
        return C2SettingResultBuilder::BadValue(me.F(me.v.level));
    }

    const bool hevc_;
    std::shared_ptr<C2StreamUsageTuning::input> usage_;
    std::shared_ptr<C2ComponentAttributesSetting> attributes_;
    std::shared_ptr<C2StreamPixelFormatInfo::input> pixelFormat_;
    std::shared_ptr<C2StreamPictureSizeInfo::input> size_;
    std::shared_ptr<C2StreamFrameRateInfo::output> frameRate_;
    std::shared_ptr<C2StreamBitrateModeTuning::output> bitrateMode_;
    std::shared_ptr<C2StreamBitrateInfo::output> bitrate_;
    std::shared_ptr<C2StreamProfileLevelInfo::output> profileLevel_;
    std::shared_ptr<C2StreamRequestSyncFrameTuning::output> syncRequest_;
    std::shared_ptr<C2StreamSyncFrameIntervalTuning::output> syncInterval_;
    std::shared_ptr<C2StreamColorAspectsInfo::input> color_;
    std::shared_ptr<C2StreamColorAspectsInfo::output> codedColor_;
};

class ProsperoEncoderComponent final : public SimpleC2Component {
  public:
    ProsperoEncoderComponent(bool hevc, c2_node_id_t id,
                             const std::shared_ptr<EncoderParams>& params)
        : SimpleC2Component(
                  std::make_shared<SimpleInterface<EncoderParams>>(nameFor(hevc), id, params)),
          params_(params),
          inUse_(hevc ? gHevcInUse : gAvcInUse) {}
    ~ProsperoEncoderComponent() override {
        closeEncoder();
        releaseSlot();
    }

    c2_status_t start() override {
        if (reserved_.exchange(true)) return C2_BAD_STATE;
        if (inUse_.exchange(true)) {
            reserved_ = false;
            return C2_NO_MEMORY;
        }
        const c2_status_t status = SimpleC2Component::start();
        if (status != C2_OK) releaseSlot();
        return status;
    }

  protected:
    c2_status_t onInit() override { return C2_OK; }
    c2_status_t onStop() override {
        onRelease();
        return C2_OK;
    }
    void onReset() override { onRelease(); }
    void onRelease() override {
        onFlush_sm();
        releaseSlot();
        std::vector<uint8_t>().swap(nv12_);
        std::vector<uint8_t>().swap(rgbConversion_);
    }
    c2_status_t onFlush_sm() override {
        closeEncoder();
        pending_.clear();  // SimpleC2Component returns flushed work to its caller.
        headerSent_ = ended_ = failed_ = false;
        return C2_OK;
    }

    void process(const std::unique_ptr<C2Work>& work,
                 const std::shared_ptr<C2BlockPool>& pool) override {
        work->workletsProcessed = 0;
        work->result = C2_OK;
        if (work->worklets.size() != 1 || !work->worklets.front()) {
            fail(*work, C2_BAD_VALUE);
            return;
        }
        auto& output = work->worklets.front()->output;
        output.ordinal = work->input.ordinal;
        output.flags = static_cast<C2FrameData::flags_t>(0);
        output.buffers.clear();
        output.configUpdate.clear();
        if (failed_ || ended_) {
            work->result = C2_BAD_STATE;
            work->workletsProcessed = 1;
            return;
        }

        const bool eos = work->input.flags & C2FrameData::FLAG_END_OF_STREAM;
        const bool hasBuffer = !work->input.buffers.empty() && work->input.buffers.front();
        if (work->input.buffers.size() > 1 ||
            (work->input.flags & C2FrameData::FLAG_CODEC_CONFIG)) {
            fail(*work, C2_BAD_VALUE);
            return;
        }
        if (hasBuffer) {
            const auto blocks = work->input.buffers.front()->data().graphicBlocks();
            if (blocks.size() != 1) {
                fail(*work, C2_BAD_VALUE);
                return;
            }
            const auto settings = params_->snapshot();
            c2_status_t status = copyInput(blocks.front(), settings);
            if (status == C2_OK) status = ensureEncoder(settings.config, pool);
            if (status == C2_OK) status = encode(work, pool, settings.sync);
            if (status != C2_OK) {
                fail(*work, status);
                return;
            }
        }
        if (eos) {
            c2_status_t status = drainEncoder(&work, pool, false);
            if (status != C2_OK) {
                fail(*work, status);
                return;
            }
            output.flags = C2FrameData::FLAG_END_OF_STREAM;
            work->workletsProcessed = 1;
            ended_ = true;
            closeEncoder();
        } else if (!hasBuffer) {
            work->workletsProcessed = 1;
        }
    }

    c2_status_t drain(uint32_t mode, const std::shared_ptr<C2BlockPool>& pool) override {
        if (mode == NO_DRAIN) return C2_OK;
        if (mode == DRAIN_CHAIN) return C2_OMITTED;
        if (failed_ || ended_) return C2_BAD_STATE;
        const bool eos = mode == DRAIN_COMPONENT_WITH_EOS;
        c2_status_t status = drainEncoder(nullptr, pool, eos);
        if (status != C2_OK) {
            failPending(status);
        } else if (eos) {
            ended_ = true;
            closeEncoder();
        } else {
            // FFmpeg's drain ends the session. Send a new IDR on the next work.
            active_.reset();
        }
        return status;
    }

  private:
    static c2_status_t backendError(int result) {
        ALOGE("Prospero Vulkan encoder failed: %d", result);
        switch (result) {
            case -ENOMEM:
                return C2_NO_MEMORY;
            case -ENODEV:
            case -ENOSYS:
                return C2_NO_INIT;
            case -EINVAL:
                return C2_BAD_VALUE;
            default:
                return C2_CORRUPTED;
        }
    }

    c2_status_t ensureEncoder(const ProsperoEncodeConfig& config,
                              const std::shared_ptr<C2BlockPool>& pool) {
        if (!backend().available()) return C2_NO_INIT;
        if (active_ == config) return C2_OK;
        int result;
        if (!encoder_) {
            ProsperoEncoder* instance = nullptr;
            result = backend().open(&instance, &config);
            if (result != PROSPERO_ENCODE_OK) return backendError(result);
            encoder_ = decltype(encoder_)(instance, backend().close);
        } else {
            // FFmpeg does not expose live Vulkan bitrate updates. Drain old work before
            // reconfiguring on the same device; the new IDR carries its parameter sets.
            if (active_) {
                c2_status_t status = drainEncoder(nullptr, pool, false);
                if (status != C2_OK) return status;
            }
            result = backend().configure(encoder_.get(), &config);
            if (result != PROSPERO_ENCODE_OK) return backendError(result);
        }
        active_ = config;
        return C2_OK;
    }

    void closeEncoder() {
        active_.reset();
        encoder_.reset();
    }

    void releaseSlot() {
        if (reserved_.exchange(false)) inUse_ = false;
    }

    c2_status_t copyInput(const C2ConstGraphicBlock& block,
                          const EncoderParams::Settings& settings) {
        const C2GraphicView mapped = block.map().get();
        if (mapped.error() != C2_OK) return mapped.error();
        const auto& cfg = settings.config;
        const uint32_t width = cfg.width, height = cfg.height;
        if (mapped.crop().left || mapped.crop().top || mapped.crop().width < width ||
            mapped.crop().height < height || !mapped.data())
            return C2_BAD_VALUE;
        const C2GraphicView view = mapped.subView(C2Rect(width, height));
        const uint32_t stride = prospero_encoder_coded_width(cfg.codec, cfg.width);
        const uint32_t vstride = prospero_encoder_coded_height(cfg.height);
        const size_t yBytes = stride * vstride;
        nv12_.resize(yBytes * 3 / 2);
        if (stride != width || vstride != height) {
            // The hardware reads whole coding blocks beyond the visible right/bottom crop.
            std::fill_n(nv12_.data(), yBytes, cfg.full_range ? 0 : 16);
            std::fill_n(nv12_.data() + yBytes, yBytes / 2, 128);
        }
        if (IsYUV420(view)) {
            if (!view.data()[0] || !view.data()[1] || !view.data()[2]) return C2_BAD_VALUE;
            MediaImage2 image = CreateYUV420SemiPlanarMediaImage2(width, height, stride, vstride);
            return ImageCopy(nv12_.data(), &image, view) == OK ? C2_OK : C2_BAD_VALUE;
        }
        const auto layout = view.layout();
        // The RGB conversion helper expects the view width and crop width to match.
        if (view.width() != width || layout.numPlanes < 3 ||
            (layout.type != C2PlanarLayout::TYPE_RGB && layout.type != C2PlanarLayout::TYPE_RGBA)) {
            return C2_BAD_VALUE;
        }
        for (int i = 0; i < 3; ++i) {
            if (!view.data()[i] || layout.planes[i].allocatedDepth != 8) return C2_BAD_VALUE;
        }
        // The framework's Surface can deliver CPU-readable RGB(A) as well as YUV420.
        const size_t visibleYBytes = width * height;
        rgbConversion_.resize(visibleYBytes * 3 / 2);
        if (ConvertRGBToPlanarYUV(rgbConversion_.data(), width, height, rgbConversion_.size(), view,
                                  settings.matrix, settings.range) != OK)
            return C2_BAD_VALUE;
        const uint8_t* u = rgbConversion_.data() + visibleYBytes;
        const uint8_t* v = u + visibleYBytes / 4;
        for (uint32_t row = 0; row < height; ++row) {
            std::memcpy(nv12_.data() + row * stride, rgbConversion_.data() + row * width, width);
        }
        for (uint32_t row = 0; row < height / 2; ++row) {
            uint8_t* uv = nv12_.data() + yBytes + row * stride;
            for (uint32_t x = 0; x < width / 2; ++x) {
                *uv++ = *u++;
                *uv++ = *v++;
            }
        }
        return C2_OK;
    }

    c2_status_t encode(const std::unique_ptr<C2Work>& work,
                       const std::shared_ptr<C2BlockPool>& pool, bool sync) {
        const uint64_t id = work->input.ordinal.frameIndex.peekull();
        if (pending_.size() >= kMaxPending || pending_.count(id)) return C2_CORRUPTED;
        const auto send = [&] {
            return backend().send(encoder_.get(), nv12_.data(),
                                  work->input.ordinal.timestamp.peekll(), id, sync);
        };
        bool eof = false;
        int result = send();
        if (result == PROSPERO_ENCODE_AGAIN) {
            c2_status_t status = collect(&work, pool, false, &eof);
            if (status != C2_OK) return status;
            if (eof) return C2_CORRUPTED;
            result = send();
        }
        if (result != PROSPERO_ENCODE_OK) return backendError(result);
        pending_.insert(id);
        if (sync) {
            // AV_PICTURE_TYPE_I is a forced IDR in FFmpeg's hardware encoder.
            C2StreamRequestSyncFrameTuning::output request(0u, C2_FALSE);
            std::vector<std::unique_ptr<C2SettingResult>> failures;
            c2_status_t status = intf()->config_vb({&request}, C2_MAY_BLOCK, &failures);
            if (status != C2_OK) return status;
        }
        c2_status_t status = collect(&work, pool, false, &eof);
        if (status != C2_OK) return status;
        return eof ? C2_CORRUPTED : C2_OK;
    }

    c2_status_t collect(const std::unique_ptr<C2Work>* current,
                        const std::shared_ptr<C2BlockPool>& pool, bool eosOnLast, bool* eof) {
        *eof = false;
        for (;;) {
            ProsperoEncodedPacket packet{};
            const int rc = backend().receive(encoder_.get(), &packet);
            if (rc == PROSPERO_ENCODE_AGAIN) return C2_OK;
            if (rc == PROSPERO_ENCODE_END) {
                *eof = true;
                return C2_OK;
            }
            if (rc != PROSPERO_ENCODE_OK) return backendError(rc);
            if (pending_.count(packet.work_id) != 1) return C2_CORRUPTED;
            std::shared_ptr<C2LinearBlock> block;
            c2_status_t status = pool->fetchLinearBlock(
                    packet.size, C2MemoryUsage(C2MemoryUsage::CPU_READ, C2MemoryUsage::CPU_WRITE),
                    &block);
            if (status != C2_OK) return status;
            C2WriteView output = block->map().get();
            if (output.error() != C2_OK) return output.error();
            if (output.capacity() < packet.size) return C2_CORRUPTED;
            std::memcpy(output.data(), packet.data, packet.size);
            auto buffer = createLinearBuffer(block, 0, packet.size);
            if (packet.sync) {
                buffer->setInfo(
                        std::make_shared<C2StreamPictureTypeMaskInfo::output>(0u, SYNC_FRAME));
            }
            std::unique_ptr<C2StreamInitDataInfo::output> csd;
            if (!headerSent_) {
                const uint8_t* data = nullptr;
                size_t size = 0;
                const int result = backend().headers(encoder_.get(), &data, &size);
                if (result != PROSPERO_ENCODE_OK) return backendError(result);
                csd = C2StreamInitDataInfo::output::AllocUnique(size, 0u);
                if (!csd) return C2_NO_MEMORY;
                std::memcpy(csd->m.value, data, size);
                headerSent_ = true;
            }
            pending_.erase(packet.work_id);
            const auto complete = [&](const std::unique_ptr<C2Work>& work) {
                auto& out = work->worklets.front()->output;
                out.ordinal = work->input.ordinal;
                out.flags = eosOnLast && pending_.empty() ? C2FrameData::FLAG_END_OF_STREAM
                                                          : static_cast<C2FrameData::flags_t>(0);
                if (csd) out.configUpdate.push_back(std::move(csd));
                if (!(work->input.flags & C2FrameData::FLAG_DROP_FRAME))
                    out.buffers.push_back(buffer);
                work->result = C2_OK;
                work->workletsProcessed = 1;
            };
            if (current && packet.work_id == (*current)->input.ordinal.frameIndex.peekull()) {
                complete(*current);
            } else {
                finish(packet.work_id, complete);
            }
        }
    }

    c2_status_t drainEncoder(const std::unique_ptr<C2Work>* current,
                             const std::shared_ptr<C2BlockPool>& pool, bool eosOnLast) {
        if (!encoder_ || !active_) return C2_OK;
        const auto sendEos = [&] { return backend().send(encoder_.get(), nullptr, 0, 0, false); };
        bool eof = false;
        int rc = sendEos();
        if (rc == PROSPERO_ENCODE_AGAIN) {
            const c2_status_t status = collect(current, pool, eosOnLast, &eof);
            if (status != C2_OK) return status;
            rc = sendEos();
        }
        if (rc != PROSPERO_ENCODE_OK && rc != PROSPERO_ENCODE_END) return backendError(rc);
        const c2_status_t status = collect(current, pool, eosOnLast, &eof);
        if (status != C2_OK) return status;
        return eof && pending_.empty() ? C2_OK : C2_CORRUPTED;
    }

    void failPending(c2_status_t status, const C2Work* current = nullptr) {
        for (uint64_t id : pending_) {
            if (current && current->input.ordinal.frameIndex.peekull() == id) continue;
            finish(id, [status](const std::unique_ptr<C2Work>& work) {
                work->result = status;
                work->workletsProcessed = 1;
            });
        }
        pending_.clear();
        closeEncoder();
        failed_ = true;
    }

    void fail(C2Work& work, c2_status_t status) {
        if (work.worklets.size() == 1 && work.worklets.front()) {
            work.worklets.front()->output.buffers.clear();
            work.worklets.front()->output.configUpdate.clear();
        }
        work.result = status;
        work.workletsProcessed = 1;
        failPending(status, &work);
    }

    const std::shared_ptr<EncoderParams> params_;
    std::atomic_bool& inUse_;
    std::atomic_bool reserved_{false};
    std::unique_ptr<ProsperoEncoder, decltype(&prospero_encoder_close)> encoder_{nullptr, nullptr};
    std::optional<ProsperoEncodeConfig> active_;
    std::unordered_set<uint64_t> pending_;
    std::vector<uint8_t> nv12_;
    std::vector<uint8_t> rgbConversion_;
    bool headerSent_ = false;
    bool ended_ = false;
    bool failed_ = false;
};

}  // namespace

std::shared_ptr<C2Component> makeProsperoEncoderComponent(
        bool hevc, c2_node_id_t id, const std::shared_ptr<C2ReflectorHelper>& reflector) {
    return std::make_shared<ProsperoEncoderComponent>(
            hevc, id, std::make_shared<EncoderParams>(hevc, reflector));
}

std::shared_ptr<C2ComponentInterface> makeProsperoEncoderInterface(
        bool hevc, c2_node_id_t id, const std::shared_ptr<C2ReflectorHelper>& reflector) {
    return std::make_shared<SimpleInterface<EncoderParams>>(
            nameFor(hevc), id, std::make_shared<EncoderParams>(hevc, reflector));
}

}  // namespace android
