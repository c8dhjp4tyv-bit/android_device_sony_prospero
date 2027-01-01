/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */
#include "prospero_video.h"

#include <errno.h>

#include <libavutil/error.h>
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_vulkan.h>

int prospero_video_open_device(AVBufferRef** device, int operation) {
    int ret = av_hwdevice_ctx_create(device, AV_HWDEVICE_TYPE_VULKAN, NULL, NULL, 0);
    if (ret < 0) return ret;
    const AVHWDeviceContext* hw = (const AVHWDeviceContext*)(*device)->data;
    const AVVulkanDeviceContext* vk = hw->hwctx;
    VkPhysicalDeviceDriverProperties driver = {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES,
    };
    VkPhysicalDeviceProperties2 props = {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,
            .pNext = &driver,
    };
    vkGetPhysicalDeviceProperties2(vk->phys_dev, &props);
    if (props.properties.vendorID == 0x1002 && props.properties.deviceID == 0x13db &&
        driver.driverID == VK_DRIVER_ID_MESA_RADV) {
        for (int i = 0; i < vk->nb_qf; ++i) {
            if (vk->qf[i].video_caps & operation) return 0;
        }
    }
    av_buffer_unref(device);
    return AVERROR(ENODEV);
}

int prospero_video_result(int result) {
    if (result == AVERROR(EAGAIN)) return PROSPERO_AGAIN;
    if (result == AVERROR_EOF) return PROSPERO_END;
    return result;
}
