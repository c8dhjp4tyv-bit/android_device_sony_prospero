/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */
#define LOG_TAG "ProsperoDecoderComponent"
#define ATRACE_TAG ATRACE_TAG_VIDEO

#include "ProsperoDecoderComponent.h"
#include "prospero_decoder.h"

#include <C2Buffer.h>
#include <C2Config.h>
#include <C2Work.h>
#include <Codec2Mapper.h>
#include <SimpleC2Component.h>
#include <SimpleC2Interface.h>
#include <dlfcn.h>
#include <log/log.h>
#include <media/stagefright/foundation/ColorUtils.h>
#include <system/graphics.h>
#include <utils/Trace.h>

#include <array>
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <initializer_list>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace android {
namespace {

constexpr uint32_t kMinDimension = 64;
constexpr uint32_t maxWidth(ProsperoDecoder codec) {
    return codec == ProsperoDecoder::Avc ? PROSPERO_AVC_MAX_WIDTH : PROSPERO_VIDEO_4K_MAX_WIDTH;
}

constexpr uint32_t maxHeight(ProsperoDecoder codec) {
    return codec == ProsperoDecoder::Avc ? PROSPERO_AVC_MAX_HEIGHT : PROSPERO_VIDEO_4K_MAX_HEIGHT;
}
constexpr uint32_t maxInputSize(ProsperoDecoder codec) {
    return codec == ProsperoDecoder::Avc ? PROSPERO_AVC_MAX_AU : PROSPERO_VIDEO_4K_MAX_AU;
}

constexpr uint32_t kOutputDelay = 16;
// Besides the 16 pictures of the DPB, FFmpeg can hold the current one and the
// last packet, before the next input. HEVC has less to reorder, which leaves
// room for the 4K picture that the backend holds back. CCodec stops queueing at
// kOutputDelay + 4, so a stream that needs more has to fail here instead of
// stalling.
constexpr size_t kMaxPending = kOutputDelay + 3;
constexpr unsigned kMaxSessions = 4;  // Per codec, matches the vendor media codec XML.
std::array<std::atomic<unsigned>, 3> gActiveSessions{};

// Only the decode worker touches this library, including when its dependencies are missing.
// The service can still register, list components and answer interface queries in that case.
class DecoderBackend {
  public:
    DecoderBackend() : handle_(dlopen("libprospero_decoder.so", RTLD_NOW | RTLD_LOCAL)) {
        if (!handle_) {
            ALOGE("Cannot load the Prospero decode backend: %s", dlerror());
            return;
        }

        open = symbol<decltype(open)>("prospero_decoder_open");
        close = symbol<decltype(close)>("prospero_decoder_close");
        send = symbol<decltype(send)>("prospero_decoder_send");
        inputDone = symbol<decltype(inputDone)>("prospero_decoder_input_done");
        freeInput = symbol<decltype(freeInput)>("prospero_decoder_input_free");
        drain = symbol<decltype(drain)>("prospero_decoder_drain");
        receive = symbol<decltype(receive)>("prospero_decoder_receive");
        flush = symbol<decltype(flush)>("prospero_decoder_flush");

        if (!available()) ALOGE("Incomplete Prospero decode backend");
    }

    ~DecoderBackend() {
        if (handle_) dlclose(handle_);
    }

    DecoderBackend(const DecoderBackend&) = delete;
    DecoderBackend& operator=(const DecoderBackend&) = delete;

    bool available() const {
        return open && close && send && inputDone && freeInput && drain && receive && flush;
    }

    decltype(&prospero_decoder_open) open = nullptr;
    decltype(&prospero_decoder_close) close = nullptr;
    decltype(&prospero_decoder_send) send = nullptr;
    decltype(&prospero_decoder_input_done) inputDone = nullptr;
    decltype(&prospero_decoder_input_free) freeInput = nullptr;
    decltype(&prospero_decoder_drain) drain = nullptr;
    decltype(&prospero_decoder_receive) receive = nullptr;
    decltype(&prospero_decoder_flush) flush = nullptr;

  private:
    template <typename T>
    T symbol(const char* name) const {
        return reinterpret_cast<T>(dlsym(handle_, name));
    }

    void* const handle_;
};

const DecoderBackend& backend() {
    static const DecoderBackend api;
    return api;
}

class DecoderParams final : public SimpleInterface<void>::BaseParams {
  public:
    DecoderParams(const std::shared_ptr<C2ReflectorHelper>& helper, const ProsperoDecoderInfo& info)
        : SimpleInterface<void>::BaseParams(helper, info.name, C2Component::KIND_DECODER,
                                            C2Component::DOMAIN_VIDEO, info.mediaType) {
        noInputReferences();   // ProsperoDecoderContext copies compressed input on submission.
        noOutputReferences();  // The Vulkan DPB never references the copied output blocks.
        noInputLatency();
        noTimeStretch();
        addParameter(DefineParam(mAttrib, C2_PARAMKEY_COMPONENT_ATTRIBUTES)
                             .withConstValue(new C2ComponentAttributesSetting(
                                     C2Component::ATTRIB_IS_TEMPORAL))
                             .build());
        addParameter(DefineParam(delay_, C2_PARAMKEY_OUTPUT_DELAY)
                             .withConstValue(new C2PortActualDelayTuning::output(
                                     info.codec == ProsperoDecoder::Vp9 ? 0u : kOutputDelay))
                             .build());
        addParameter(
                DefineParam(size_, C2_PARAMKEY_PICTURE_SIZE)
                        .withDefault(new C2StreamPictureSizeInfo::output(0u, 320, 240))
                        .withFields(
                                {C2F(size_, width).inRange(kMinDimension, maxWidth(info.codec), 2),
                                 C2F(size_, height)
                                         .inRange(kMinDimension, maxHeight(info.codec), 2)})
                        .withSetter(SetPictureSize)
                        .build());
        if (info.codec == ProsperoDecoder::Hevc) {
            addParameter(
                    DefineParam(pixel_, C2_PARAMKEY_PIXEL_FORMAT)
                            .withDefault(new C2StreamPixelFormatInfo::output(
                                    0u, HAL_PIXEL_FORMAT_YCBCR_420_888))
                            .withFields({C2F(pixel_, value)
                                                 .oneOf({HAL_PIXEL_FORMAT_YCBCR_420_888,
                                                         HAL_PIXEL_FORMAT_YCBCR_P010,
                                                         HAL_PIXEL_FORMAT_IMPLEMENTATION_DEFINED})})
                            .withSetter(
                                    Setter<C2StreamPixelFormatInfo::output>::StrictValueWithNoDeps)
                            .build());
        } else {
            addParameter(DefineParam(pixel_, C2_PARAMKEY_PIXEL_FORMAT)
                                 .withConstValue(new C2StreamPixelFormatInfo::output(
                                         0u, HAL_PIXEL_FORMAT_YCBCR_420_888))
                                 .build());
        }
        switch (info.codec) {
            case ProsperoDecoder::Avc:
                addProfileLevels(
                        {C2Config::PROFILE_AVC_CONSTRAINED_BASELINE, C2Config::PROFILE_AVC_BASELINE,
                         C2Config::PROFILE_AVC_MAIN, C2Config::PROFILE_AVC_CONSTRAINED_HIGH,
                         C2Config::PROFILE_AVC_PROGRESSIVE_HIGH, C2Config::PROFILE_AVC_HIGH},
                        {C2Config::LEVEL_AVC_1, C2Config::LEVEL_AVC_1B, C2Config::LEVEL_AVC_1_1,
                         C2Config::LEVEL_AVC_1_2, C2Config::LEVEL_AVC_1_3, C2Config::LEVEL_AVC_2,
                         C2Config::LEVEL_AVC_2_1, C2Config::LEVEL_AVC_2_2, C2Config::LEVEL_AVC_3,
                         C2Config::LEVEL_AVC_3_1, C2Config::LEVEL_AVC_3_2, C2Config::LEVEL_AVC_4,
                         C2Config::LEVEL_AVC_4_1, C2Config::LEVEL_AVC_4_2});
                break;
            case ProsperoDecoder::Hevc:
                addHdrStaticInfo();
                addProfileLevels({C2Config::PROFILE_HEVC_MAIN, C2Config::PROFILE_HEVC_MAIN_10},
                                 {C2Config::LEVEL_HEVC_MAIN_1, C2Config::LEVEL_HEVC_MAIN_2,
                                  C2Config::LEVEL_HEVC_MAIN_2_1, C2Config::LEVEL_HEVC_MAIN_3,
                                  C2Config::LEVEL_HEVC_MAIN_3_1, C2Config::LEVEL_HEVC_MAIN_4,
                                  C2Config::LEVEL_HEVC_MAIN_4_1, C2Config::LEVEL_HEVC_MAIN_5,
                                  C2Config::LEVEL_HEVC_MAIN_5_1});
                break;
            case ProsperoDecoder::Vp9:
                addProfileLevels(
                        {C2Config::PROFILE_VP9_0},
                        {C2Config::LEVEL_VP9_1, C2Config::LEVEL_VP9_1_1, C2Config::LEVEL_VP9_2,
                         C2Config::LEVEL_VP9_2_1, C2Config::LEVEL_VP9_3, C2Config::LEVEL_VP9_3_1,
                         C2Config::LEVEL_VP9_4, C2Config::LEVEL_VP9_4_1, C2Config::LEVEL_VP9_5,
                         C2Config::LEVEL_VP9_5_1});
                break;
        }
        addParameter(DefineParam(maxInput_, C2_PARAMKEY_INPUT_MAX_BUFFER_SIZE)
                             .withConstValue(new C2StreamMaxBufferSizeInfo::input(
                                     0u, maxInputSize(info.codec)))
                             .build());
        addParameter(DefineParam(defaultColor_, C2_PARAMKEY_DEFAULT_COLOR_ASPECTS)
                             .withDefault(new C2StreamColorAspectsTuning::output(0u))
                             .withFields({C2F(defaultColor_, range)
                                                  .inRange(C2Color::RANGE_UNSPECIFIED,
                                                           C2Color::RANGE_OTHER),
                                          C2F(defaultColor_, primaries)
                                                  .inRange(C2Color::PRIMARIES_UNSPECIFIED,
                                                           C2Color::PRIMARIES_OTHER),
                                          C2F(defaultColor_, transfer)
                                                  .inRange(C2Color::TRANSFER_UNSPECIFIED,
                                                           C2Color::TRANSFER_OTHER),
                                          C2F(defaultColor_, matrix)
                                                  .inRange(C2Color::MATRIX_UNSPECIFIED,
                                                           C2Color::MATRIX_OTHER)})
                             .withSetter(SetColor<C2StreamColorAspectsTuning::output>)
                             .build());
        addParameter(DefineParam(codedColor_, C2_PARAMKEY_VUI_COLOR_ASPECTS)
                             .withDefault(new C2StreamColorAspectsInfo::input(0u))
                             .withFields({C2F(codedColor_, range)
                                                  .inRange(C2Color::RANGE_UNSPECIFIED,
                                                           C2Color::RANGE_OTHER),
                                          C2F(codedColor_, primaries)
                                                  .inRange(C2Color::PRIMARIES_UNSPECIFIED,
                                                           C2Color::PRIMARIES_OTHER),
                                          C2F(codedColor_, transfer)
                                                  .inRange(C2Color::TRANSFER_UNSPECIFIED,
                                                           C2Color::TRANSFER_OTHER),
                                          C2F(codedColor_, matrix)
                                                  .inRange(C2Color::MATRIX_UNSPECIFIED,
                                                           C2Color::MATRIX_OTHER)})
                             .withSetter(SetColor<C2StreamColorAspectsInfo::input>)
                             .build());
        addParameter(DefineParam(color_, C2_PARAMKEY_COLOR_ASPECTS)
                             .withDefault(new C2StreamColorAspectsInfo::output(0u))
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
                             .withSetter(MergeColor, defaultColor_, codedColor_)
                             .build());
    }

  private:
    void addHdrStaticInfo() {
        addParameter(
                DefineParam(hdrStatic_, C2_PARAMKEY_HDR_STATIC_INFO)
                        .withDefault(new C2StreamHdrStaticMetadataInfo::output(
                                0u, C2HdrStaticMetadataStruct{}))
                        .withFields({C2F(hdrStatic_, mastering.red.x).inRange(0, 1),
                                     C2F(hdrStatic_, mastering.red.y).inRange(0, 1),
                                     C2F(hdrStatic_, mastering.green.x).inRange(0, 1),
                                     C2F(hdrStatic_, mastering.green.y).inRange(0, 1),
                                     C2F(hdrStatic_, mastering.blue.x).inRange(0, 1),
                                     C2F(hdrStatic_, mastering.blue.y).inRange(0, 1),
                                     C2F(hdrStatic_, mastering.white.x).inRange(0, 1),
                                     C2F(hdrStatic_, mastering.white.y).inRange(0, 1),
                                     C2F(hdrStatic_, mastering.maxLuminance).inRange(0, 65535),
                                     C2F(hdrStatic_, mastering.minLuminance).inRange(0, 6.5535),
                                     C2F(hdrStatic_, maxCll).inRange(0, 65535),
                                     C2F(hdrStatic_, maxFall).inRange(0, 65535)})
                        .withSetter(+[](bool, C2P<C2StreamHdrStaticMetadataInfo::output>&) {
                            return C2R::Ok();
                        })
                        .build());
    }

    void addProfileLevels(std::initializer_list<C2Config::profile_t> profiles,
                          std::initializer_list<C2Config::level_t> levels) {
        addParameter(DefineParam(profile_, C2_PARAMKEY_PROFILE_LEVEL)
                             .withDefault(new C2StreamProfileLevelInfo::input(0u, *profiles.begin(),
                                                                              *(levels.end() - 1)))
                             .withFields({C2F(profile_, profile)
                                                  .oneOf(std::vector<uint32_t>(profiles.begin(),
                                                                               profiles.end())),
                                          C2F(profile_, level)
                                                  .oneOf(std::vector<uint32_t>(levels.begin(),
                                                                               levels.end()))})
                             .withSetter(SetProfileLevel)
                             .build());
    }

    template <typename T>
    static C2R SetColor(bool, C2P<T>& me) {
        return me.F(me.v.range)
                .validatePossible(me.v.range)
                .plus(me.F(me.v.primaries).validatePossible(me.v.primaries))
                .plus(me.F(me.v.transfer).validatePossible(me.v.transfer))
                .plus(me.F(me.v.matrix).validatePossible(me.v.matrix));
    }

    static C2R MergeColor(bool, C2P<C2StreamColorAspectsInfo::output>& me,
                          const C2P<C2StreamColorAspectsTuning::output>& def,
                          const C2P<C2StreamColorAspectsInfo::input>& coded) {
        me.set().range = coded.v.range ? coded.v.range : def.v.range;
        me.set().primaries = coded.v.primaries ? coded.v.primaries : def.v.primaries;
        me.set().transfer = coded.v.transfer ? coded.v.transfer : def.v.transfer;
        me.set().matrix = coded.v.matrix ? coded.v.matrix : def.v.matrix;
        return C2R::Ok();
    }

    static C2R SetProfileLevel(bool, C2P<C2StreamProfileLevelInfo::input>& me) {
        // Accept any level: many streams declare a higher one than they need.
        if (!me.F(me.v.profile).supportsNow(me.v.profile)) {
            return C2SettingResultBuilder::BadValue(me.F(me.v.profile));
        }
        return C2R::Ok();
    }

    static C2R SetPictureSize(bool, const C2P<C2StreamPictureSizeInfo::output>& old,
                              C2P<C2StreamPictureSizeInfo::output>& next) {
        C2R result = C2R::Ok();
        if (!next.F(next.v.width).supportsAtAll(next.v.width)) {
            result = result.plus(C2SettingResultBuilder::BadValue(next.F(next.v.width)));
            next.set().width = old.v.width;
        }
        if (!next.F(next.v.height).supportsAtAll(next.v.height)) {
            result = result.plus(C2SettingResultBuilder::BadValue(next.F(next.v.height)));
            next.set().height = old.v.height;
        }
        return result;
    }

    std::shared_ptr<C2PortActualDelayTuning::output> delay_;
    std::shared_ptr<C2StreamHdrStaticMetadataInfo::output> hdrStatic_;
    std::shared_ptr<C2StreamPictureSizeInfo::output> size_;
    std::shared_ptr<C2StreamPixelFormatInfo::output> pixel_;
    std::shared_ptr<C2StreamProfileLevelInfo::input> profile_;
    std::shared_ptr<C2StreamMaxBufferSizeInfo::input> maxInput_;
    std::shared_ptr<C2StreamColorAspectsTuning::output> defaultColor_;
    std::shared_ptr<C2StreamColorAspectsInfo::input> codedColor_;
    std::shared_ptr<C2StreamColorAspectsInfo::output> color_;
};

// Flexible 8-bit output can be planar or shared chroma; P010 uses 16-bit
// little-endian words with the ten sample bits in the high positions.
bool validPlane(const uint8_t* dst, const C2PlaneInfo& layout, int cols, int sampleBytes) {
    const bool p010 = sampleBytes == 2;
    return dst && cols > 0 && layout.colInc >= sampleBytes && layout.rowInc > 0 &&
           layout.allocatedDepth == static_cast<uint32_t>(p010 ? 16 : 8) &&
           layout.bitDepth == static_cast<uint32_t>(p010 ? 10 : 8) &&
           layout.rightShift == static_cast<uint32_t>(p010 ? 6 : 0) &&
           static_cast<int64_t>(layout.rowInc) >=
                   sampleBytes + static_cast<int64_t>(cols - 1) * layout.colInc;
}

void copyRows(uint8_t* dst, int dstStride, const uint8_t* src, int srcStride, int bytes, int rows) {
    if (dstStride == bytes && srcStride == bytes) {
        std::memcpy(dst, src, static_cast<size_t>(bytes) * rows);
        return;
    }
    for (int y = 0; y < rows; ++y) {
        std::memcpy(dst + static_cast<ptrdiff_t>(y) * dstStride,
                    src + static_cast<ptrdiff_t>(y) * srcStride, bytes);
    }
}

void copyPlane(uint8_t* dst, const C2PlaneInfo& layout, const uint8_t* src, int stride,
               int sourceStep, int cols, int rows, int srcBytes, int dstBytes) {
    if (srcBytes == dstBytes && layout.colInc == dstBytes && sourceStep == srcBytes) {
        copyRows(dst, layout.rowInc, src, stride, cols * srcBytes, rows);
        return;
    }
    for (int y = 0; y < rows; ++y) {
        for (int x = 0; x < cols; ++x) {
            uint8_t* out = dst + static_cast<ptrdiff_t>(y) * layout.rowInc +
                           static_cast<ptrdiff_t>(x) * layout.colInc;
            const uint8_t* in = src + static_cast<ptrdiff_t>(y) * stride + x * sourceStep;
            if (srcBytes == dstBytes) {
                std::memcpy(out, in, srcBytes);
            } else if (dstBytes == 1) {
                // P010 is little-endian; the high byte is the original top 8 bits.
                *out = in[1];
            } else {
                out[0] = 0;
                out[1] = in[0];
            }
        }
    }
}

void fill(const C2Work& work, C2FrameData& output, C2FrameData::flags_t flags,
          const std::shared_ptr<C2Buffer>& buffer) {
    output.flags = flags;
    output.ordinal = work.input.ordinal;
    output.buffers.clear();
    if (buffer && !(work.input.flags & C2FrameData::FLAG_DROP_FRAME))
        output.buffers.push_back(buffer);
}

class ProsperoDecoderComponent final : public SimpleC2Component {
  public:
    ProsperoDecoderComponent(const ProsperoDecoderInfo& info, c2_node_id_t id,
                             const std::shared_ptr<C2ReflectorHelper>& reflector)
        : SimpleC2Component(makeProsperoDecoderInterface(info, id, reflector)),
          info_(info),
          sessions_(gActiveSessions[static_cast<size_t>(info.codec)]) {}

    ~ProsperoDecoderComponent() override {
        closeDecoder();
        releaseSession();
    }

    // Fail here rather than at the first picture, so that the framework can
    // reclaim a decoder from another app.
    c2_status_t start() override {
        if (reserved_.exchange(true)) return C2_BAD_STATE;
        if (sessions_.fetch_add(1) >= kMaxSessions) {
            releaseSession();
            return C2_NO_MEMORY;
        }
        const c2_status_t status = SimpleC2Component::start();
        if (status != C2_OK) releaseSession();
        return status;
    }

    c2_status_t drain_nb(drain_mode_t mode) override {
        // FFmpeg cannot empty the reorder queue without also ending the stream.
        if (mode != DRAIN_COMPONENT_WITH_EOS) return C2_BAD_VALUE;
        return SimpleC2Component::drain_nb(mode);
    }

  protected:
    c2_status_t onInit() override { return C2_OK; }
    c2_status_t onStop() override {
        onRelease();
        return C2_OK;
    }
    void onReset() override { onRelease(); }
    void onRelease() override {
        closeDecoder();
        releaseSession();
        csd_.clear();
        pending_.clear();
        resetOutputInfo();
        requestedFormat_.reset();
        allowCsd_ = true;
        receivingCsd_ = failed_ = false;
    }
    c2_status_t onFlush_sm() override {
        if (failed_) closeDecoder();
        if (decoder_) backend().flush(decoder_.get());
        trackedInputs_.clear();
        pending_.clear();  // SimpleC2Component returns pending work to the caller of flush.
        resetOutputInfo();
        // Keep the old CSD for seek; if the client sends CSD again, replace it.
        allowCsd_ = true;
        receivingCsd_ = failed_ = false;
        return C2_OK;
    }

    void process(const std::unique_ptr<C2Work>& work,
                 const std::shared_ptr<C2BlockPool>& pool) override {
        work->result = C2_OK;
        work->workletsProcessed = 0;
        if (work->worklets.size() != 1 || !work->worklets.front()) {
            fail(work.get(), C2_BAD_VALUE);
            return;
        }
        auto& output = work->worklets.front()->output;
        fill(*work, output, static_cast<C2FrameData::flags_t>(0), nullptr);
        output.configUpdate.clear();
        if (failed_) {
            completeError(*work, C2_BAD_STATE);
            return;
        }
        const bool eos = work->input.flags & C2FrameData::FLAG_END_OF_STREAM;
        const bool config = work->input.flags & C2FrameData::FLAG_CODEC_CONFIG;
        const uint64_t id = work->input.ordinal.frameIndex.peekull();
        if (pending_.count(id)) {
            fail(work.get(), C2_BAD_VALUE);
            return;
        }

        std::optional<C2ReadView> view;
        if (!work->input.buffers.empty()) {
            if (work->input.buffers.size() != 1) {
                fail(work.get(), C2_BAD_VALUE);
                return;
            }
            if (work->input.buffers.front()) {
                const auto blocks = work->input.buffers.front()->data().linearBlocks();
                if (blocks.size() != 1 || blocks.front().size() > maxInputSize(info_.codec)) {
                    fail(work.get(), C2_BAD_VALUE);
                    return;
                }
                view.emplace(blocks.front().map().get());
                if (view->error() != C2_OK) {
                    fail(work.get(), view->error());
                    return;
                }
            }
        }
        const size_t size = view ? view->capacity() : 0;
        const uint8_t* bytes = size ? view->data() : nullptr;
        if (size && !bytes) {
            fail(work.get(), C2_BAD_VALUE);
            return;
        }

        if (config) {
            if (!allowCsd_ || eos) {
                fail(work.get(), C2_BAD_VALUE);
                return;
            }
            if (size) {
                if (!receivingCsd_) {
                    closeDecoder();
                    csd_.clear();
                    receivingCsd_ = true;
                }
                if (size > PROSPERO_DECODER_MAX_CSD - csd_.size()) {
                    fail(work.get(), C2_BAD_VALUE);
                    return;
                }
                csd_.insert(csd_.end(), bytes, bytes + size);
            }
            work->workletsProcessed = 1;
            return;
        }
        if (size) {
            allowCsd_ = false;
            if (!decoder_) {
                c2_status_t status = openDecoder();
                if (status != C2_OK) {
                    fail(work.get(), status);
                    return;
                }
            }
            if (pending_.size() >= kMaxPending) {
                fail(work.get(), C2_CORRUPTED);
                return;
            }
            ProsperoInput* input = nullptr;
            auto send = [&]() {
                ATRACE_NAME("ProsperoVideo/submit");
                return backend().send(decoder_.get(), bytes, size, id,
                                      info_.codec != ProsperoDecoder::Vp9 ? &input : nullptr);
            };
            bool backendEos = false;
            int rc = send();
            if (rc == PROSPERO_DECODER_AGAIN) {
                c2_status_t status = collect(&work, pool, &backendEos);
                if (status != C2_OK || backendEos) {
                    fail(work.get(), status != C2_OK ? status : C2_CORRUPTED);
                    return;
                }
                rc = send();
            }
            if (rc != PROSPERO_DECODER_OK) {
                fail(work.get(), backendError(rc));
                return;
            }
            pending_.insert(id);
            if (input) trackedInputs_.emplace(id, InputToken(input, backend().freeInput));
            c2_status_t status = collect(&work, pool, &backendEos);
            if (status != C2_OK || backendEos) {
                fail(work.get(), status != C2_OK ? status : C2_CORRUPTED);
                return;
            }
        }
        if (eos) {
            c2_status_t status = finishStream(&work, pool);
            if (status != C2_OK) {
                fail(work.get(), status);
                return;
            }
            fill(*work, output, C2FrameData::FLAG_END_OF_STREAM, nullptr);
            work->workletsProcessed = 1;
            endStream();
        } else if (!size) {
            work->workletsProcessed = 1;
        }
    }

    c2_status_t drain(uint32_t mode, const std::shared_ptr<C2BlockPool>& pool) override {
        if (mode == NO_DRAIN) return C2_OK;
        if (mode != DRAIN_COMPONENT_WITH_EOS) return C2_BAD_VALUE;
        if (failed_) return C2_BAD_STATE;
        c2_status_t status = finishStream(nullptr, pool);
        if (status == C2_OK)
            endStream();
        else
            fail(nullptr, status);
        return status;
    }

  private:
    c2_status_t backendError(int rc) const {
        ALOGE("%s: hardware decode backend error: %d", info_.name, rc);
        if (rc == -ENOMEM) return C2_NO_MEMORY;
        if (rc == -ENODEV || rc == -ENOSYS) return C2_NO_INIT;
        return C2_CORRUPTED;
    }

    c2_status_t openDecoder() {
        const auto& api = backend();
        if (!api.available()) return C2_NO_INIT;
        ProsperoDecoderContext* instance = nullptr;
        const auto codec = info_.codec == ProsperoDecoder::Hevc  ? PROSPERO_CODEC_HEVC
                           : info_.codec == ProsperoDecoder::Vp9 ? PROSPERO_CODEC_VP9
                                                                 : PROSPERO_CODEC_AVC;
        int rc = api.open(&instance, codec, 0, 0, csd_.data(), csd_.size());
        if (rc != PROSPERO_DECODER_OK) return backendError(rc);
        decoder_ = decltype(decoder_)(instance, api.close);
        return C2_OK;
    }

    void closeDecoder() {
        trackedInputs_.clear();
        decoder_.reset();
    }

    void releaseSession() {
        if (reserved_.exchange(false)) sessions_.fetch_sub(1);
    }

    void resetOutputInfo() {
        width_ = height_ = 0;
        format_ = 0;
        codedColor_.reset();
        outputHdr_.reset();
        outputColor_.reset();
    }

    void endStream() {
        // The next input starts a new stream. Keep the previous CSD unless it is replaced.
        closeDecoder();
        resetOutputInfo();
        allowCsd_ = true;
        receivingCsd_ = false;
    }

    static void completeError(C2Work& work, c2_status_t status) {
        work.result = status;
        // SimpleC2Component keeps work with workletsProcessed == 0 pending, even on error.
        work.workletsProcessed = 1;
        if (!work.worklets.empty() && work.worklets.front()) {
            auto& out = work.worklets.front()->output;
            fill(work, out, static_cast<C2FrameData::flags_t>(0), nullptr);
            out.configUpdate.clear();
        }
    }

    void fail(C2Work* current, c2_status_t status) {
        failed_ = true;
        for (uint64_t id : pending_) {
            finish(id,
                   [status](const std::unique_ptr<C2Work>& work) { completeError(*work, status); });
        }
        pending_.clear();
        trackedInputs_.clear();
        if (current) completeError(*current, status);
    }

    void completeHidden(const std::unique_ptr<C2Work>* current, bool eof) {
        // A decoded picture need not be displayed, e.g. HEVC random access and
        // H.264 open GOP leading pictures after a seek, or the second field of
        // a frame. Do not age out reordered pictures by guessing.
        for (auto it = trackedInputs_.begin(); it != trackedInputs_.end();) {
            if (!eof && !backend().inputDone(it->second.get())) {
                ++it;
                continue;
            }
            const uint64_t id = it->first;
            it = trackedInputs_.erase(it);
            const auto flags = eof && !current && pending_.size() == 1
                                       ? C2FrameData::FLAG_END_OF_STREAM
                                       : static_cast<C2FrameData::flags_t>(0);
            pending_.erase(id);
            const auto complete = [flags](const std::unique_ptr<C2Work>& work) {
                fill(*work, work->worklets.front()->output, flags, nullptr);
                work->workletsProcessed = 1;
            };
            if (current && (*current)->input.ordinal.frameIndex.peekull() == id)
                complete(*current);
            else
                finish(id, complete);
        }
    }

    c2_status_t getOutputFormat(const ProsperoVideoFrame& frame, uint32_t* format) {
        *format = HAL_PIXEL_FORMAT_YCBCR_420_888;
        if (info_.codec != ProsperoDecoder::Hevc) return C2_OK;
        if (!requestedFormat_) {
            C2StreamPixelFormatInfo::output request(0u);
            const c2_status_t status = intf()->query_vb({&request}, {}, C2_MAY_BLOCK, nullptr);
            if (status != C2_OK) return status;
            requestedFormat_ = request.value;
        }
        // Cache the client's choice separately: reporting our actual gralloc
        // format back to Codec2 also updates the port's pixel-format parameter.
        if (*requestedFormat_ == HAL_PIXEL_FORMAT_YCBCR_P010 ||
            (*requestedFormat_ == HAL_PIXEL_FORMAT_IMPLEMENTATION_DEFINED &&
             frame.pixel_format == PROSPERO_VIDEO_P010)) {
            *format = HAL_PIXEL_FORMAT_YCBCR_P010;
        }
        return C2_OK;
    }

    c2_status_t copyFrame(const ProsperoVideoFrame& frame, uint32_t format,
                          const std::shared_ptr<C2BlockPool>& pool,
                          std::shared_ptr<C2Buffer>* buffer) {
        if (!pool || !frame.y || !frame.uv || frame.width < static_cast<int>(kMinDimension) ||
            frame.height < static_cast<int>(kMinDimension) ||
            static_cast<uint32_t>(frame.width) > maxWidth(info_.codec) ||
            static_cast<uint32_t>(frame.height) > maxHeight(info_.codec)) {
            return C2_BAD_VALUE;
        }
        std::shared_ptr<C2GraphicBlock> block;
        const uint32_t width = static_cast<uint32_t>(frame.width);
        const uint32_t height = static_cast<uint32_t>(frame.height);
        const int srcBytes = frame.pixel_format == PROSPERO_VIDEO_P010 ? 2 : 1;
        const int dstBytes = format == HAL_PIXEL_FORMAT_YCBCR_P010 ? 2 : 1;
        const int rowBytes = frame.width * srcBytes;
        if (frame.stride_y < rowBytes || frame.stride_uv < rowBytes || (frame.width & 1) ||
            (frame.height & 1))
            return C2_CORRUPTED;
        c2_status_t status;
        {
            ATRACE_NAME("ProsperoVideo/gralloc-dequeue");
            status = pool->fetchGraphicBlock(width, height, format,
                                             {C2MemoryUsage::CPU_READ, C2MemoryUsage::CPU_WRITE},
                                             &block);
        }
        if (status != C2_OK) return status;
        if (!block) return C2_NO_MEMORY;
        {
            ATRACE_NAME("ProsperoVideo/gralloc-map-and-copy");
            C2GraphicView view = block->map().get();
            if (view.error() != C2_OK) return view.error();
            const auto layout = view.layout();
            const auto data = view.data();
            const auto y = C2PlanarLayout::PLANE_Y;
            const auto u = C2PlanarLayout::PLANE_U;
            const auto v = C2PlanarLayout::PLANE_V;
            if (!data || layout.type != C2PlanarLayout::TYPE_YUV || layout.numPlanes < 3 ||
                view.width() < width || view.height() < height ||
                !validPlane(data[y], layout.planes[y], frame.width, dstBytes) ||
                !validPlane(data[u], layout.planes[u], frame.width / 2, dstBytes) ||
                !validPlane(data[v], layout.planes[v], frame.width / 2, dstBytes)) {
                return C2_CORRUPTED;
            }
            ATRACE_NAME("ProsperoVideo/gralloc-copy");
            copyPlane(data[y], layout.planes[y], frame.y, frame.stride_y, srcBytes, frame.width,
                      frame.height, srcBytes, dstBytes);
            const auto& up = layout.planes[u];
            const auto& vp = layout.planes[v];
            if (srcBytes == dstBytes && up.rootIx == vp.rootIx && up.colInc == 2 * dstBytes &&
                up.colInc == vp.colInc && up.rowInc == vp.rowInc && up.rowInc >= rowBytes &&
                data[v] == data[u] + dstBytes) {
                // Don't walk a WC AMD gralloc allocation twice with interleaved
                // byte stores. NV12/P010 already match the downloaded format.
                copyRows(data[u], up.rowInc, frame.uv, frame.stride_uv, rowBytes, frame.height / 2);
            } else {
                copyPlane(data[u], up, frame.uv, frame.stride_uv, 2 * srcBytes, frame.width / 2,
                          frame.height / 2, srcBytes, dstBytes);
                copyPlane(data[v], vp, frame.uv + srcBytes, frame.stride_uv, 2 * srcBytes,
                          frame.width / 2, frame.height / 2, srcBytes, dstBytes);
            }
        }
        *buffer = createGraphicBuffer(block, C2Rect(width, height));
        return *buffer ? C2_OK : C2_NO_MEMORY;
    }

    c2_status_t getFrameColor(const ProsperoVideoFrame& frame,
                              C2StreamColorAspectsInfo::output* color) {
        const std::array vui{frame.color_primaries, frame.color_transfer, frame.color_matrix,
                             frame.color_range};
        if (codedColor_ != vui) {
            ColorAspects aspects;
            ColorUtils::convertIsoColorAspectsToCodecAspects(
                    frame.color_primaries, frame.color_transfer, frame.color_matrix,
                    frame.color_range == 2, aspects);
            C2StreamColorAspectsInfo::input coded(0u);
            (void)C2Mapper::map(aspects.mPrimaries, &coded.primaries);
            (void)C2Mapper::map(aspects.mTransfer, &coded.transfer);
            (void)C2Mapper::map(aspects.mMatrixCoeffs, &coded.matrix);
            if (frame.color_range) (void)C2Mapper::map(aspects.mRange, &coded.range);
            std::vector<std::unique_ptr<C2SettingResult>> failures;
            c2_status_t status = intf()->config_vb({&coded}, C2_MAY_BLOCK, &failures);
            if (status != C2_OK) return status;
            codedColor_ = vui;
        }
        return intf()->query_vb({color}, {}, C2_MAY_BLOCK, nullptr);
    }

    bool updateHdrStatic(const ProsperoVideoFrame& frame, const std::shared_ptr<C2Buffer>& buffer,
                         std::shared_ptr<C2StreamHdrStaticMetadataInfo::output>* info) {
        if (info_.codec != ProsperoDecoder::Hevc) return false;
        const auto& p = frame.hdr_static.chromaticity;
        C2HdrStaticMetadataStruct metadata{};
        metadata.mastering.red = {p[0][0], p[0][1]};
        metadata.mastering.green = {p[1][0], p[1][1]};
        metadata.mastering.blue = {p[2][0], p[2][1]};
        metadata.mastering.white = {p[3][0], p[3][1]};
        metadata.mastering.maxLuminance = frame.hdr_static.max_luminance;
        metadata.mastering.minLuminance = frame.hdr_static.min_luminance;
        metadata.maxCll = frame.hdr_static.max_cll;
        metadata.maxFall = frame.hdr_static.max_fall;
        *info = std::make_shared<C2StreamHdrStaticMetadataInfo::output>(0u, metadata);
        if (metadata.mastering.maxLuminance > 0 || metadata.maxCll > 0 || metadata.maxFall > 0)
            buffer->setInfo(*info);
        const bool changed = !outputHdr_ || *outputHdr_ != **info;
        outputHdr_ = **info;
        return changed;
    }

    c2_status_t collect(const std::unique_ptr<C2Work>* current,
                        const std::shared_ptr<C2BlockPool>& pool, bool* backendEos,
                        bool draining = false) {
        *backendEos = false;
        // With one FFmpeg thread, VP9 has no delayed output. One sample may
        // contain only a hidden reference, or yield multiple visible pictures.
        using Complete = std::function<void(const std::unique_ptr<C2Work>&, C2FrameData::flags_t)>;
        Complete lastVp9Output;
        for (;;) {
            ProsperoVideoFrame frame{};
            int rc;
            {
                ATRACE_NAME("ProsperoVideo/receive-and-download");
                rc = backend().receive(decoder_.get(), &frame);
            }
            if (rc == PROSPERO_DECODER_AGAIN) {
                if (info_.codec == ProsperoDecoder::Vp9 && current) {
                    const auto id = (*current)->input.ordinal.frameIndex.peekull();
                    if (pending_.erase(id)) {
                        if ((*current)->input.flags & C2FrameData::FLAG_END_OF_STREAM) {
                            if (lastVp9Output) {
                                cloneAndSend(id, *current,
                                             [&](const std::unique_ptr<C2Work>& work) {
                                                 lastVp9Output(work, C2FrameData::FLAG_INCOMPLETE);
                                             });
                            }
                        } else if (lastVp9Output) {
                            lastVp9Output(*current, static_cast<C2FrameData::flags_t>(0));
                        } else {
                            (*current)->workletsProcessed = 1;
                        }
                    }
                }
                completeHidden(current, /*eof=*/false);
                return C2_OK;
            }
            if (rc == PROSPERO_DECODER_END) {
                completeHidden(current, /*eof=*/true);
                *backendEos = true;
                return C2_OK;
            }
            if (rc != PROSPERO_DECODER_OK) return backendError(rc);
            if (pending_.count(frame.work_id) != 1) return C2_CORRUPTED;
            std::shared_ptr<C2Buffer> buffer;
            uint32_t pixelFormat;
            c2_status_t status = getOutputFormat(frame, &pixelFormat);
            if (status != C2_OK) return status;
            status = copyFrame(frame, pixelFormat, pool, &buffer);
            if (status != C2_OK) return status;
            const bool changed = frame.width != width_ || frame.height != height_;
            const C2StreamPictureSizeInfo::output size(0u, frame.width, frame.height);
            if (changed) {
                auto copiedSize = size;
                std::vector<std::unique_ptr<C2SettingResult>> failures;
                status = intf()->config_vb({&copiedSize}, C2_MAY_BLOCK, &failures);
                if (status != C2_OK) return status;
                width_ = frame.width;
                height_ = frame.height;
            }
            const C2StreamPixelFormatInfo::output format(0u, pixelFormat);
            const bool formatChanged =
                    info_.codec == ProsperoDecoder::Hevc && format_ != format.value;
            if (formatChanged) {
                auto copiedFormat = format;
                std::vector<std::unique_ptr<C2SettingResult>> failures;
                status = intf()->config_vb({&copiedFormat}, C2_MAY_BLOCK, &failures);
                if (status != C2_OK) return status;
                format_ = format.value;
            }
            auto color = std::make_shared<C2StreamColorAspectsInfo::output>(0u);
            status = getFrameColor(frame, color.get());
            if (status != C2_OK) return status;
            buffer->setInfo(color);
            const std::array colorValues{
                    static_cast<uint32_t>(color->range), static_cast<uint32_t>(color->primaries),
                    static_cast<uint32_t>(color->transfer), static_cast<uint32_t>(color->matrix)};
            const bool colorChanged = outputColor_ != colorValues;
            outputColor_ = colorValues;

            std::shared_ptr<C2StreamHdrStaticMetadataInfo::output> hdr;
            const bool hdrChanged = updateHdrStatic(frame, buffer, &hdr);
            const auto complete =
                    [buffer, size, changed, format, formatChanged, color, colorChanged, hdr,
                     hdrChanged](const std::unique_ptr<C2Work>& work, C2FrameData::flags_t flags) {
                        auto& out = work->worklets.front()->output;
                        fill(*work, out, flags, buffer);
                        if (changed) out.configUpdate.push_back(C2Param::Copy(size));
                        if (formatChanged) out.configUpdate.push_back(C2Param::Copy(format));
                        if (colorChanged) out.configUpdate.push_back(C2Param::Copy(*color));
                        if (hdrChanged) out.configUpdate.push_back(C2Param::Copy(*hdr));
                        work->result = C2_OK;
                        work->workletsProcessed = 1;
                    };
            const bool isCurrent =
                    current && (*current)->input.ordinal.frameIndex.peekull() == frame.work_id;
            if (info_.codec == ProsperoDecoder::Vp9) {
                if (!isCurrent) return C2_CORRUPTED;
                if (lastVp9Output) {
                    cloneAndSend(frame.work_id, *current, [&](const std::unique_ptr<C2Work>& work) {
                        lastVp9Output(work, C2FrameData::FLAG_INCOMPLETE);
                    });
                }
                lastVp9Output = complete;
                continue;
            }
            const bool appendEos =
                    isCurrent && ((*current)->input.flags & C2FrameData::FLAG_END_OF_STREAM);
            const auto flags = appendEos ? C2FrameData::FLAG_INCOMPLETE
                               : draining && !current && pending_.size() == 1
                                       ? C2FrameData::FLAG_END_OF_STREAM
                                       : static_cast<C2FrameData::flags_t>(0);
            const auto completeWork = [&](const std::unique_ptr<C2Work>& work) {
                complete(work, flags);
            };
            pending_.erase(frame.work_id);
            trackedInputs_.erase(frame.work_id);
            if (appendEos)
                cloneAndSend(frame.work_id, *current, completeWork);
            else if (isCurrent)
                completeWork(*current);
            else
                finish(frame.work_id, completeWork);
        }
    }

    c2_status_t finishStream(const std::unique_ptr<C2Work>* current,
                             const std::shared_ptr<C2BlockPool>& pool) {
        if (!decoder_) return C2_OK;
        int rc = backend().drain(decoder_.get());
        bool backendEos = false;
        if (rc == PROSPERO_DECODER_AGAIN) {
            c2_status_t status = collect(current, pool, &backendEos);
            if (status != C2_OK || backendEos) return status != C2_OK ? status : C2_CORRUPTED;
            rc = backend().drain(decoder_.get());
        }
        if (rc != PROSPERO_DECODER_OK) return backendError(rc);
        c2_status_t status = collect(current, pool, &backendEos, /*draining=*/true);
        if (status != C2_OK) return status;
        return backendEos && pending_.empty() ? C2_OK : C2_CORRUPTED;
    }

    using InputToken = std::unique_ptr<ProsperoInput, decltype(&prospero_decoder_input_free)>;
    const ProsperoDecoderInfo info_;
    std::atomic<unsigned>& sessions_;
    std::atomic_bool reserved_{false};
    std::unique_ptr<ProsperoDecoderContext, decltype(&prospero_decoder_close)> decoder_{nullptr,
                                                                                        nullptr};
    std::vector<uint8_t> csd_;
    std::unordered_set<uint64_t> pending_;
    std::unordered_map<uint64_t, InputToken> trackedInputs_;
    std::optional<std::array<int, 4>> codedColor_;
    std::optional<C2StreamHdrStaticMetadataInfo::output> outputHdr_;
    std::optional<std::array<uint32_t, 4>> outputColor_;
    int width_ = 0;
    int height_ = 0;
    uint32_t format_ = 0;
    std::optional<uint32_t> requestedFormat_;
    bool allowCsd_ = true;
    bool receivingCsd_ = false;
    bool failed_ = false;
};

}  // namespace

std::shared_ptr<C2Component> makeProsperoDecoderComponent(
        const ProsperoDecoderInfo& info, c2_node_id_t id,
        const std::shared_ptr<C2ReflectorHelper>& reflector) {
    return std::make_shared<ProsperoDecoderComponent>(info, id, reflector);
}

std::shared_ptr<C2ComponentInterface> makeProsperoDecoderInterface(
        const ProsperoDecoderInfo& info, c2_node_id_t id,
        const std::shared_ptr<C2ReflectorHelper>& reflector) {
    return std::make_shared<SimpleInterface<DecoderParams>>(
            info.name, id, std::make_shared<DecoderParams>(reflector, info));
}

}  // namespace android
