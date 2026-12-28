// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <gneiss/function/audio/audio_context.h>
#if GNEISS_HAS_AUDIO_DEVICE
#include <miniaudio.h>
#endif
namespace gneiss {
#if GNEISS_HAS_AUDIO_DEVICE
struct audio_context::device {
  ma_context context{};
  ma_device output{};
};
void audio_context::release_device::operator()(device* value) const noexcept {
  ma_device_uninit(&value->output);
  ma_context_uninit(&value->context);
  delete value;
}
bool audio_context::start_device(bool silent_test) {
  if (closed_ || device_)
    return false;
  auto candidate = std::make_unique<device>();
  ma_backend backend = ma_backend_null;
  auto& context = candidate->context;
  if (ma_context_init(silent_test ? &backend : nullptr, silent_test ? 1 : 0, nullptr, &context) !=
      MA_SUCCESS)
    return false;
  ma_device_config config = ma_device_config_init(ma_device_type_playback);
  config.playback.format = ma_format_f32;
  config.playback.channels = 2;
  config.sampleRate = rate_;
  config.periodSizeInFrames = 256;
  config.pUserData = this;
  config.dataCallback = [](ma_device* driver, void* output, const void*, ma_uint32 n) {
    static_cast<audio_context*>(driver->pUserData)
        ->render({static_cast<float*>(output), static_cast<std::size_t>(n) * 2});
  };
  if ((!silent_test && context.backend == ma_backend_null) ||
      ma_device_init(&context, &config, &candidate->output) != MA_SUCCESS) {
    ma_context_uninit(&context);
    return false;
  }
  device_.reset(candidate.release());
  if (ma_device_start(&device_->output) != MA_SUCCESS) {
    stop_device();
    return false;
  }
  return true;
}
void audio_context::stop_device() noexcept {
  // uninit 完成后控制端重新取得唯一消费权，无需下一次设备回调。
  device_.reset();
  for (auto& v : pool_)
    v.stream.render({});
}
#else
void audio_context::release_device::operator()(device*) const noexcept {}
#endif
}
