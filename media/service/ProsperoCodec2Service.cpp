/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */
#include "ProsperoDecoderComponent.h"
#include "ProsperoEncoderComponent.h"

#include <C2PlatformSupport.h>
#include <android-base/logging.h>
#include <android/binder_manager.h>
#include <android/binder_process.h>
#include <codec2/aidl/ComponentStore.h>
#include <minijail.h>
#include <util/C2InterfaceHelper.h>

#include <csignal>
#include <memory>
#include <string>
#include <vector>

namespace {

namespace c2aidl = ::aidl::android::hardware::media::c2;
constexpr char kInstance[] = "default";
constexpr char kSeccomp[] =
        "/vendor/etc/seccomp_policy/android.hardware.media.c2-default-seccomp_policy";
constexpr char kExtendedSeccomp[] =
        "/vendor/etc/seccomp_policy/android.hardware.media.c2-prospero.policy";
constexpr C2Component::rank_t kHardwareRank = 256;
constexpr uint32_t kBinderThreads = 8;

class ProsperoStore final : public C2ComponentStore {
  public:
    ProsperoStore()
        : platform_(android::GetCodec2PlatformComponentStore()),
          reflector_(std::static_pointer_cast<C2ReflectorHelper>(platform_->getParamReflector())) {}

    C2String getName() const override { return kInstance; }

    c2_status_t createComponent(C2String name, std::shared_ptr<C2Component>* component) override {
        if (!component) return C2_BAD_VALUE;
        component->reset();
        if (name == android::kProsperoAvcEncoderName || name == android::kProsperoHevcEncoderName) {
            *component = android::makeProsperoEncoderComponent(
                    name == android::kProsperoHevcEncoderName, 0, reflector_);
            return *component ? C2_OK : C2_NO_MEMORY;
        }
        for (const auto& decoder : android::kProsperoDecoders) {
            if (name != decoder.name) continue;
            *component = android::makeProsperoDecoderComponent(decoder, 0, reflector_);
            return *component ? C2_OK : C2_NO_MEMORY;
        }
        return C2_NOT_FOUND;
    }

    c2_status_t createInterface(C2String name,
                                std::shared_ptr<C2ComponentInterface>* intf) override {
        if (!intf) return C2_BAD_VALUE;
        intf->reset();
        if (name == android::kProsperoAvcEncoderName || name == android::kProsperoHevcEncoderName) {
            *intf = android::makeProsperoEncoderInterface(name == android::kProsperoHevcEncoderName,
                                                          0, reflector_);
            return *intf ? C2_OK : C2_NO_MEMORY;
        }
        for (const auto& decoder : android::kProsperoDecoders) {
            if (name != decoder.name) continue;
            *intf = android::makeProsperoDecoderInterface(decoder, 0, reflector_);
            return *intf ? C2_OK : C2_NO_MEMORY;
        }
        return C2_NOT_FOUND;
    }

    std::vector<std::shared_ptr<const C2Component::Traits>> listComponents() override {
        std::vector<std::shared_ptr<const C2Component::Traits>> components;

        for (const auto& decoder : android::kProsperoDecoders) {
            components.push_back(
                    makeTraits(decoder.name, decoder.mediaType, C2Component::KIND_DECODER));
        }

        components.push_back(makeTraits(android::kProsperoAvcEncoderName, "video/avc",
                                        C2Component::KIND_ENCODER));
        components.push_back(makeTraits(android::kProsperoHevcEncoderName, "video/hevc",
                                        C2Component::KIND_ENCODER));

        return components;
    }

    c2_status_t copyBuffer(std::shared_ptr<C2GraphicBuffer>,
                           std::shared_ptr<C2GraphicBuffer>) override {
        return C2_OMITTED;
    }

    // Use the platform allocator without exposing its codec components.
    c2_status_t query_sm(const std::vector<C2Param*>& stack,
                         const std::vector<C2Param::Index>& indices,
                         std::vector<std::unique_ptr<C2Param>>* params) const override {
        return platform_->query_sm(stack, indices, params);
    }

    c2_status_t config_sm(const std::vector<C2Param*>& params,
                          std::vector<std::unique_ptr<C2SettingResult>>* failures) override {
        return platform_->config_sm(params, failures);
    }

    std::shared_ptr<C2ParamReflector> getParamReflector() const override { return reflector_; }

    c2_status_t querySupportedParams_nb(
            std::vector<std::shared_ptr<C2ParamDescriptor>>* params) const override {
        return platform_->querySupportedParams_nb(params);
    }

    c2_status_t querySupportedValues_sm(
            std::vector<C2FieldSupportedValuesQuery>& fields) const override {
        return platform_->querySupportedValues_sm(fields);
    }

  private:
    static std::shared_ptr<const C2Component::Traits> makeTraits(const char* name,
                                                                 const char* mediaType,
                                                                 C2Component::kind_t kind) {
        auto traits = std::make_shared<C2Component::Traits>();
        traits->name = name;
        traits->domain = C2Component::DOMAIN_VIDEO;
        traits->kind = kind;
        traits->rank = kHardwareRank;
        traits->mediaType = mediaType;
        traits->owner = kInstance;
        return traits;
    }

    std::shared_ptr<C2ComponentStore> platform_;
    std::shared_ptr<C2ReflectorHelper> reflector_;
};

}  // namespace

int main() {
    std::signal(SIGPIPE, SIG_IGN);
    android::SetUpMinijail(kSeccomp, kExtendedSeccomp);
    ABinderProcess_setThreadPoolMaxThreadCount(kBinderThreads);
    ABinderProcess_startThreadPool();
    // Defer FFmpeg and GPU initialization to avoid blocking boot.
    auto binderStore = ::ndk::SharedRefBase::make<c2aidl::utils::ComponentStore>(
            std::make_shared<ProsperoStore>());
    const std::string name = std::string(c2aidl::IComponentStore::descriptor) + "/" + kInstance;
    const binder_exception_t status =
            AServiceManager_addService(binderStore->asBinder().get(), name.c_str());
    if (status != EX_NONE) {
        LOG(ERROR) << "Cannot register Prospero Codec2 store " << name << ": " << status;
        return 1;
    }
    ABinderProcess_joinThreadPool();
    return 0;
}
