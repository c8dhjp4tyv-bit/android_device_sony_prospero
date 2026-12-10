/* SPDX-License-Identifier: Apache-2.0 */
#define LOG_TAG "ProsperoAvcComponent"

#include "ProsperoAvcComponent.h"
#include "prospero_avc.h"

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

#include <array>
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <unordered_set>
#include <vector>

namespace android {
namespace {

constexpr uint32_t kMinDimension = 64;
constexpr uint32_t kMaxWidth = PROSPERO_AVC_MAX_WIDTH;
constexpr uint32_t kMaxHeight = PROSPERO_AVC_MAX_HEIGHT;
constexpr uint32_t kOutputDelay = 16;
constexpr size_t kMaxPending = kOutputDelay + 1;
constexpr unsigned kMaxSessions = 2;  // Matches the vendor media codec XML.
std::atomic<unsigned> gActiveSessions{0};

// Only the decode worker touches this library, including when its dependencies are missing.
// The service can still register, list components and answer interface queries in that case.
class AvcBackend {
public:
    AvcBackend() : handle_(dlopen("libprospero_avc.so", RTLD_NOW | RTLD_LOCAL)) {
        if (!handle_) {
            ALOGE("Cannot load the Prospero AVC backend: %s", dlerror());
            return;
        }
        open = reinterpret_cast<decltype(open)>(dlsym(handle_, "prospero_avc_open"));
        close = reinterpret_cast<decltype(close)>(dlsym(handle_, "prospero_avc_close"));
        send = reinterpret_cast<decltype(send)>(dlsym(handle_, "prospero_avc_send"));
        drain = reinterpret_cast<decltype(drain)>(dlsym(handle_, "prospero_avc_drain"));
        receive = reinterpret_cast<decltype(receive)>(dlsym(handle_, "prospero_avc_receive"));
        flush = reinterpret_cast<decltype(flush)>(dlsym(handle_, "prospero_avc_flush"));
        if (!available()) ALOGE("Incomplete Prospero AVC backend");
    }

    ~AvcBackend() { if (handle_) dlclose(handle_); }
    AvcBackend(const AvcBackend&) = delete;
    AvcBackend& operator=(const AvcBackend&) = delete;
    bool available() const { return open && close && send && drain && receive && flush; }

    decltype(&prospero_avc_open) open = nullptr;
    decltype(&prospero_avc_close) close = nullptr;
    decltype(&prospero_avc_send) send = nullptr;
    decltype(&prospero_avc_drain) drain = nullptr;
    decltype(&prospero_avc_receive) receive = nullptr;
    decltype(&prospero_avc_flush) flush = nullptr;

private:
    void* const handle_;
};

const AvcBackend& backend() {
    static const AvcBackend api;
    return api;
}

class AvcParams final : public SimpleInterface<void>::BaseParams {
public:
    explicit AvcParams(const std::shared_ptr<C2ReflectorHelper>& helper)
        : SimpleInterface<void>::BaseParams(helper, kProsperoAvcName,
              C2Component::KIND_DECODER, C2Component::DOMAIN_VIDEO, "video/avc") {
        noInputReferences();  // ProsperoAvc copies compressed input on submission.
        noOutputReferences(); // The Vulkan DPB never references the copied output blocks.
        noInputLatency();
        noTimeStretch();
        addParameter(DefineParam(mAttrib, C2_PARAMKEY_COMPONENT_ATTRIBUTES)
            .withConstValue(new C2ComponentAttributesSetting(C2Component::ATTRIB_IS_TEMPORAL))
            .build());
        addParameter(DefineParam(delay_, C2_PARAMKEY_OUTPUT_DELAY)
            .withConstValue(new C2PortActualDelayTuning::output(kOutputDelay)).build());
        addParameter(DefineParam(size_, C2_PARAMKEY_PICTURE_SIZE)
            .withDefault(new C2StreamPictureSizeInfo::output(0u, 320, 240))
            .withFields({C2F(size_, width).inRange(kMinDimension, kMaxWidth, 2),
                         C2F(size_, height).inRange(kMinDimension, kMaxHeight, 2)})
            .withSetter(SetPictureSize).build());
        addParameter(DefineParam(pixel_, C2_PARAMKEY_PIXEL_FORMAT)
            .withConstValue(new C2StreamPixelFormatInfo::output(0u, HAL_PIXEL_FORMAT_YCBCR_420_888))
            .build());
        addParameter(DefineParam(profile_, C2_PARAMKEY_PROFILE_LEVEL)
            .withDefault(new C2StreamProfileLevelInfo::input(0u,
                    C2Config::PROFILE_AVC_CONSTRAINED_BASELINE, C2Config::LEVEL_AVC_4_1))
            .withFields({
                C2F(profile_, profile).oneOf({
                    C2Config::PROFILE_AVC_CONSTRAINED_BASELINE, C2Config::PROFILE_AVC_BASELINE,
                    C2Config::PROFILE_AVC_MAIN, C2Config::PROFILE_AVC_CONSTRAINED_HIGH,
                    C2Config::PROFILE_AVC_PROGRESSIVE_HIGH, C2Config::PROFILE_AVC_HIGH}),
                C2F(profile_, level).oneOf({
                    C2Config::LEVEL_AVC_1, C2Config::LEVEL_AVC_1B, C2Config::LEVEL_AVC_1_1,
                    C2Config::LEVEL_AVC_1_2, C2Config::LEVEL_AVC_1_3, C2Config::LEVEL_AVC_2,
                    C2Config::LEVEL_AVC_2_1, C2Config::LEVEL_AVC_2_2, C2Config::LEVEL_AVC_3,
                    C2Config::LEVEL_AVC_3_1, C2Config::LEVEL_AVC_3_2, C2Config::LEVEL_AVC_4,
                    C2Config::LEVEL_AVC_4_1})})
            .withSetter(SetProfileLevel).build());
        addParameter(DefineParam(maxInput_, C2_PARAMKEY_INPUT_MAX_BUFFER_SIZE)
            .withConstValue(new C2StreamMaxBufferSizeInfo::input(0u, PROSPERO_AVC_MAX_AU)).build());
        addParameter(DefineParam(defaultColor_, C2_PARAMKEY_DEFAULT_COLOR_ASPECTS)
            .withDefault(new C2StreamColorAspectsTuning::output(0u))
            .withFields({C2F(defaultColor_, range).inRange(C2Color::RANGE_UNSPECIFIED, C2Color::RANGE_OTHER),
                         C2F(defaultColor_, primaries).inRange(C2Color::PRIMARIES_UNSPECIFIED, C2Color::PRIMARIES_OTHER),
                         C2F(defaultColor_, transfer).inRange(C2Color::TRANSFER_UNSPECIFIED, C2Color::TRANSFER_OTHER),
                         C2F(defaultColor_, matrix).inRange(C2Color::MATRIX_UNSPECIFIED, C2Color::MATRIX_OTHER)})
            .withSetter(SetColor<C2StreamColorAspectsTuning::output>).build());
        addParameter(DefineParam(codedColor_, C2_PARAMKEY_VUI_COLOR_ASPECTS)
            .withDefault(new C2StreamColorAspectsInfo::input(0u))
            .withFields({C2F(codedColor_, range).inRange(C2Color::RANGE_UNSPECIFIED, C2Color::RANGE_OTHER),
                         C2F(codedColor_, primaries).inRange(C2Color::PRIMARIES_UNSPECIFIED, C2Color::PRIMARIES_OTHER),
                         C2F(codedColor_, transfer).inRange(C2Color::TRANSFER_UNSPECIFIED, C2Color::TRANSFER_OTHER),
                         C2F(codedColor_, matrix).inRange(C2Color::MATRIX_UNSPECIFIED, C2Color::MATRIX_OTHER)})
            .withSetter(SetColor<C2StreamColorAspectsInfo::input>).build());
        addParameter(DefineParam(color_, C2_PARAMKEY_COLOR_ASPECTS)
            .withDefault(new C2StreamColorAspectsInfo::output(0u))
            .withFields({C2F(color_, range).inRange(C2Color::RANGE_UNSPECIFIED, C2Color::RANGE_OTHER),
                         C2F(color_, primaries).inRange(C2Color::PRIMARIES_UNSPECIFIED, C2Color::PRIMARIES_OTHER),
                         C2F(color_, transfer).inRange(C2Color::TRANSFER_UNSPECIFIED, C2Color::TRANSFER_OTHER),
                         C2F(color_, matrix).inRange(C2Color::MATRIX_UNSPECIFIED, C2Color::MATRIX_OTHER)})
            .withSetter(MergeColor, defaultColor_, codedColor_).build());
    }
private:
    template<typename T>
    static C2R SetColor(bool, C2P<T>& me) {
        return me.F(me.v.range).validatePossible(me.v.range)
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
        C2R result = C2R::Ok();
        if (!me.F(me.v.profile).supportsNow(me.v.profile)) {
            result = result.plus(C2SettingResultBuilder::BadValue(me.F(me.v.profile)));
        }
        if (!me.F(me.v.level).supportsNow(me.v.level)) {
            result = result.plus(C2SettingResultBuilder::BadValue(me.F(me.v.level)));
        }
        return result;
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
    std::shared_ptr<C2StreamPictureSizeInfo::output> size_;
    std::shared_ptr<C2StreamPixelFormatInfo::output> pixel_;
    std::shared_ptr<C2StreamProfileLevelInfo::input> profile_;
    std::shared_ptr<C2StreamMaxBufferSizeInfo::input> maxInput_;
    std::shared_ptr<C2StreamColorAspectsTuning::output> defaultColor_;
    std::shared_ptr<C2StreamColorAspectsInfo::input> codedColor_;
    std::shared_ptr<C2StreamColorAspectsInfo::output> color_;
};

// Gralloc may return planar YV12 or a layout with shared chroma storage.
// C2GraphicView provides separate channel pointers and strides for both.
bool copyPlane(uint8_t* dst, const C2PlaneInfo& layout, const uint8_t* src,
               int stride, int sourceStep, int cols, int rows) {
    if (!dst || !src || layout.colInc <= 0 || layout.rowInc <= 0 ||
        layout.allocatedDepth != 8 || layout.bitDepth != 8 ||
        stride < 1 + (cols - 1) * sourceStep ||
        static_cast<int64_t>(layout.rowInc) < 1 + static_cast<int64_t>(cols - 1) * layout.colInc) {
        return false;
    }
    for (int y = 0; y < rows; ++y) {
        if (layout.colInc == 1 && sourceStep == 1) {
            std::memcpy(dst, src, static_cast<size_t>(cols));
        } else {
            for (int x = 0; x < cols; ++x) {
                dst[static_cast<ptrdiff_t>(x) * layout.colInc] = src[x * sourceStep];
            }
        }
        if (y + 1 < rows) {
            dst += layout.rowInc;
            src += stride;
        }
    }
    return true;
}

void fill(const C2Work& work, C2FrameData& output, C2FrameData::flags_t flags,
          const std::shared_ptr<C2Buffer>& buffer) {
    output.flags = flags;
    output.ordinal = work.input.ordinal;
    output.buffers.clear();
    if (buffer && !(work.input.flags & C2FrameData::FLAG_DROP_FRAME)) output.buffers.push_back(buffer);
}

class ProsperoAvcComponent final : public SimpleC2Component {
public:
    ProsperoAvcComponent(c2_node_id_t id, const std::shared_ptr<C2ReflectorHelper>& reflector)
        : SimpleC2Component(std::make_shared<SimpleInterface<AvcParams>>(
              kProsperoAvcName, id, std::make_shared<AvcParams>(reflector))) {}

    ~ProsperoAvcComponent() override { closeDecoder(); }

    c2_status_t drain_nb(drain_mode_t mode) override {
        // FFmpeg cannot empty the reorder queue without also ending the stream.
        if (mode != DRAIN_COMPONENT_WITH_EOS) return C2_BAD_VALUE;
        return SimpleC2Component::drain_nb(mode);
    }

protected:
    c2_status_t onInit() override { return C2_OK; }
    c2_status_t onStop() override { onRelease(); return C2_OK; }
    void onReset() override { onRelease(); }
    void onRelease() override {
        closeDecoder();
        csd_.clear();
        pending_.clear();
        resetOutputInfo();
        allowCsd_ = true;
        receivingCsd_ = failed_ = false;
    }
    c2_status_t onFlush_sm() override {
        if (failed_) closeDecoder();
        if (decoder_) backend().flush(decoder_.get());
        pending_.clear(); // SimpleC2Component returns pending work to the caller of flush.
        resetOutputInfo();
        // Keep the old CSD for seek; if the client sends CSD again, replace it.
        allowCsd_ = true;
        receivingCsd_ = failed_ = false;
        return C2_OK;
    }

    void process(const std::unique_ptr<C2Work>& work, const std::shared_ptr<C2BlockPool>& pool) override {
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
        if (pending_.count(id)) { fail(work.get(), C2_BAD_VALUE); return; }

        std::optional<C2ReadView> view;
        if (!work->input.buffers.empty()) {
            if (work->input.buffers.size() != 1) { fail(work.get(), C2_BAD_VALUE); return; }
            if (work->input.buffers.front()) {
                const auto blocks = work->input.buffers.front()->data().linearBlocks();
                if (blocks.size() != 1 || blocks.front().size() > PROSPERO_AVC_MAX_AU) {
                    fail(work.get(), C2_BAD_VALUE);
                    return;
                }
                view.emplace(blocks.front().map().get());
                if (view->error() != C2_OK) { fail(work.get(), view->error()); return; }
            }
        }
        const size_t size = view ? view->capacity() : 0;
        const uint8_t* bytes = size ? view->data() : nullptr;
        if (size && !bytes) { fail(work.get(), C2_BAD_VALUE); return; }

        if (config) {
            if (!allowCsd_ || eos) { fail(work.get(), C2_BAD_VALUE); return; }
            if (size) {
                if (!receivingCsd_) {
                    closeDecoder();
                    csd_.clear();
                    receivingCsd_ = true;
                }
                if (size > PROSPERO_AVC_MAX_CSD - csd_.size()) {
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
                if (status != C2_OK) { fail(work.get(), status); return; }
            }
            if (pending_.size() >= kMaxPending) { fail(work.get(), C2_CORRUPTED); return; }
            auto send = [&]() {
                return backend().send(decoder_.get(), bytes, size,
                                      work->input.ordinal.timestamp.peekll(), INT64_MIN, id);
            };
            bool backendEos = false;
            int rc = send();
            if (rc == PROSPERO_AVC_AGAIN) {
                c2_status_t status = collect(&work, pool, &backendEos);
                if (status != C2_OK || backendEos) {
                    fail(work.get(), status != C2_OK ? status : C2_CORRUPTED);
                    return;
                }
                rc = send();
            }
            if (rc != PROSPERO_AVC_OK) { fail(work.get(), backendError(rc)); return; }
            pending_.insert(id);
            c2_status_t status = collect(&work, pool, &backendEos);
            if (status != C2_OK || backendEos) {
                fail(work.get(), status != C2_OK ? status : C2_CORRUPTED);
                return;
            }
        }
        if (eos) {
            c2_status_t status = finishStream(&work, pool);
            if (status != C2_OK) { fail(work.get(), status); return; }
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
        if (status == C2_OK) endStream();
        else fail(nullptr, status);
        return status;
    }

private:
    static c2_status_t backendError(int rc) {
        ALOGE("Prospero hardware AVC backend error: %d", rc);
        if (rc == -ENOMEM) return C2_NO_MEMORY;
        if (rc == -ENODEV || rc == -ENOSYS) return C2_NO_INIT;
        return C2_CORRUPTED;
    }

    c2_status_t openDecoder() {
        const auto& api = backend();
        if (!api.available()) return C2_NO_INIT;
        if (gActiveSessions.fetch_add(1, std::memory_order_relaxed) >= kMaxSessions) {
            gActiveSessions.fetch_sub(1, std::memory_order_relaxed);
            return C2_NO_MEMORY;
        }
        ProsperoAvc* instance = nullptr;
        int rc = api.open(&instance, 0, 0, csd_.data(), csd_.size());
        if (rc != PROSPERO_AVC_OK) {
            gActiveSessions.fetch_sub(1, std::memory_order_relaxed);
            return backendError(rc);
        }
        decoder_ = decltype(decoder_)(instance, api.close);
        return C2_OK;
    }

    void closeDecoder() {
        if (!decoder_) return;
        decoder_.reset();
        gActiveSessions.fetch_sub(1, std::memory_order_relaxed);
    }

    void resetOutputInfo() {
        width_ = height_ = 0;
        codedColor_.reset();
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
            finish(id, [status](const std::unique_ptr<C2Work>& work) { completeError(*work, status); });
        }
        pending_.clear();
        if (current) completeError(*current, status);
    }

    c2_status_t copyFrame(const ProsperoAvcFrame& frame, const std::shared_ptr<C2BlockPool>& pool,
                          std::shared_ptr<C2Buffer>* buffer) {
        if (!pool || !frame.y || !frame.uv || frame.width < static_cast<int>(kMinDimension) ||
            frame.height < static_cast<int>(kMinDimension) ||
            static_cast<uint32_t>(frame.width) > kMaxWidth || static_cast<uint32_t>(frame.height) > kMaxHeight) {
            return C2_BAD_VALUE;
        }
        std::shared_ptr<C2GraphicBlock> block;
        const uint32_t width = static_cast<uint32_t>(frame.width);
        const uint32_t height = static_cast<uint32_t>(frame.height);
        // Prospero minigbm resolves flexible 4:2:0 to NV12. Its luma and
        // interleaved chroma pitches are both compatible with GFX10 linear import.
        c2_status_t status = pool->fetchGraphicBlock(width, height,
            HAL_PIXEL_FORMAT_YCBCR_420_888,
            {C2MemoryUsage::CPU_READ, C2MemoryUsage::CPU_WRITE}, &block);
        if (status != C2_OK) return status;
        if (!block) return C2_NO_MEMORY;
        {
            C2GraphicView view = block->map().get();
            if (view.error() != C2_OK) return view.error();
            const auto layout = view.layout();
            const auto data = view.data();
            const auto y = C2PlanarLayout::PLANE_Y;
            const auto u = C2PlanarLayout::PLANE_U;
            const auto v = C2PlanarLayout::PLANE_V;
            if (!data || layout.type != C2PlanarLayout::TYPE_YUV || layout.numPlanes < 3 ||
                view.width() < width || view.height() < height ||
                !copyPlane(data[y], layout.planes[y], frame.y, frame.stride_y, 1, frame.width, frame.height) ||
                !copyPlane(data[u], layout.planes[u], frame.uv, frame.stride_uv, 2, frame.width / 2, frame.height / 2) ||
                !copyPlane(data[v], layout.planes[v], frame.uv + 1, frame.stride_uv, 2, frame.width / 2, frame.height / 2)) {
                return C2_CORRUPTED;
            }
        }
        *buffer = createGraphicBuffer(block, C2Rect(width, height));
        return *buffer ? C2_OK : C2_NO_MEMORY;
    }

    c2_status_t getFrameColor(const ProsperoAvcFrame& frame, C2StreamColorAspectsInfo::output* color) {
        const std::array vui{frame.color_primaries, frame.color_transfer,
                             frame.color_matrix, frame.color_range};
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

    c2_status_t collect(const std::unique_ptr<C2Work>* current, const std::shared_ptr<C2BlockPool>& pool,
                        bool* backendEos, bool draining = false) {
        *backendEos = false;
        for (;;) {
            ProsperoAvcFrame frame{};
            const int rc = backend().receive(decoder_.get(), &frame);
            if (rc == PROSPERO_AVC_AGAIN) return C2_OK;
            if (rc == PROSPERO_AVC_END) { *backendEos = true; return C2_OK; }
            if (rc != PROSPERO_AVC_OK) return backendError(rc);
            if (pending_.count(frame.work_id) != 1) return C2_CORRUPTED;
            std::shared_ptr<C2Buffer> buffer;
            c2_status_t status = copyFrame(frame, pool, &buffer);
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
            auto color = std::make_shared<C2StreamColorAspectsInfo::output>(0u);
            status = getFrameColor(frame, color.get());
            if (status != C2_OK) return status;
            buffer->setInfo(color);
            const std::array colorValues{static_cast<uint32_t>(color->range),
                                         static_cast<uint32_t>(color->primaries),
                                         static_cast<uint32_t>(color->transfer),
                                         static_cast<uint32_t>(color->matrix)};
            const bool colorChanged = outputColor_ != colorValues;
            outputColor_ = colorValues;

            const bool isCurrent = current && (*current)->input.ordinal.frameIndex.peekull() == frame.work_id;
            const bool appendEos = isCurrent && ((*current)->input.flags & C2FrameData::FLAG_END_OF_STREAM);
            const auto flags = appendEos ? C2FrameData::FLAG_INCOMPLETE
                : draining && !current && pending_.size() == 1 ? C2FrameData::FLAG_END_OF_STREAM
                : static_cast<C2FrameData::flags_t>(0);
            const auto complete = [buffer, size, changed, color, colorChanged, flags](const std::unique_ptr<C2Work>& work) {
                auto& out = work->worklets.front()->output;
                fill(*work, out, flags, buffer);
                if (changed) out.configUpdate.push_back(C2Param::Copy(size));
                if (colorChanged) out.configUpdate.push_back(C2Param::Copy(*color));
                work->result = C2_OK;
                work->workletsProcessed = 1;
            };
            pending_.erase(frame.work_id);
            if (appendEos) cloneAndSend(frame.work_id, *current, complete);
            else if (isCurrent) complete(*current);
            else finish(frame.work_id, complete);
        }
    }

    c2_status_t finishStream(const std::unique_ptr<C2Work>* current, const std::shared_ptr<C2BlockPool>& pool) {
        if (!decoder_) return C2_OK;
        int rc = backend().drain(decoder_.get());
        bool backendEos = false;
        if (rc == PROSPERO_AVC_AGAIN) {
            c2_status_t status = collect(current, pool, &backendEos);
            if (status != C2_OK || backendEos) return status != C2_OK ? status : C2_CORRUPTED;
            rc = backend().drain(decoder_.get());
        }
        if (rc != PROSPERO_AVC_OK) return backendError(rc);
        c2_status_t status = collect(current, pool, &backendEos, /*draining=*/true);
        if (status != C2_OK) return status;
        return backendEos && pending_.empty() ? C2_OK : C2_CORRUPTED;
    }

    std::unique_ptr<ProsperoAvc, decltype(&prospero_avc_close)> decoder_{nullptr, nullptr};
    std::vector<uint8_t> csd_;
    std::unordered_set<uint64_t> pending_;
    std::optional<std::array<int, 4>> codedColor_;
    std::optional<std::array<uint32_t, 4>> outputColor_;
    int width_ = 0;
    int height_ = 0;
    bool allowCsd_ = true;
    bool receivingCsd_ = false;
    bool failed_ = false;
};

}  // namespace

std::shared_ptr<C2Component> makeProsperoAvcComponent(
        c2_node_id_t id, const std::shared_ptr<C2ReflectorHelper>& reflector) {
    return std::make_shared<ProsperoAvcComponent>(id, reflector);
}

std::shared_ptr<C2ComponentInterface> makeProsperoAvcInterface(
        c2_node_id_t id, const std::shared_ptr<C2ReflectorHelper>& reflector) {
    return std::make_shared<SimpleInterface<AvcParams>>(kProsperoAvcName, id,
                                                       std::make_shared<AvcParams>(reflector));
}

}  // namespace android
