/**
 * @file src/nvenc/nvenc_rate_control.h
 * @brief Shared NVENC bitrate/VBV reconfiguration planning helpers.
 */
#pragma once

#include <algorithm>
#include <cstdint>
#include <limits>

namespace nvenc {

  struct bitrate_reconfig_plan_t {
    std::uint32_t average_bitrate_bps = 0;
    std::uint32_t max_bitrate_bps = 0;
    std::uint32_t vbv_buffer_size_bits = 0;
    bool update_vbv = false;
    bool reset_encoder = false;
    bool force_idr = false;
  };

  /**
   * @brief Compute updated NVENC rate-control parameters across AVC, HEVC, and AV1.
   *
   * Scales VBV buffer size proportionally whenever a custom VBV buffer size is active so
   * dynamic bitrate increases (including H.264/AVC and AV1) do not remain capped by the
   * initial VBV window, and resets encoder state when raising bitrate.
   */
  inline bitrate_reconfig_plan_t
  plan_bitrate_reconfigure(
    int new_bitrate_kbps,
    std::uint32_t prev_average_bitrate_bps,
    std::uint32_t old_vbv_buffer_size_bits,
    bool is_vbr
  ) noexcept {
    bitrate_reconfig_plan_t plan;
    if (new_bitrate_kbps <= 0) {
      plan.vbv_buffer_size_bits = old_vbv_buffer_size_bits;
      return plan;
    }

    const std::uint64_t clamped_kbps = static_cast<std::uint64_t>(new_bitrate_kbps);
    const std::uint64_t new_avg_bps = clamped_kbps * 1000ULL;
    plan.average_bitrate_bps = static_cast<std::uint32_t>(
      std::min<std::uint64_t>(new_avg_bps, std::numeric_limits<std::uint32_t>::max()));

    const std::uint64_t new_max_bps = is_vbr ? (clamped_kbps * 1500ULL) : new_avg_bps;
    plan.max_bitrate_bps = static_cast<std::uint32_t>(
      std::min<std::uint64_t>(new_max_bps, std::numeric_limits<std::uint32_t>::max()));

    if (old_vbv_buffer_size_bits > 0 && prev_average_bitrate_bps > 0) {
      const std::uint64_t scaled = (new_avg_bps * old_vbv_buffer_size_bits) / prev_average_bitrate_bps;
      plan.vbv_buffer_size_bits = static_cast<std::uint32_t>(
        std::clamp<std::uint64_t>(scaled, 100000ULL, std::numeric_limits<std::uint32_t>::max()));
      plan.update_vbv = true;
    }
    else {
      plan.vbv_buffer_size_bits = old_vbv_buffer_size_bits;
    }

    if (new_avg_bps > prev_average_bitrate_bps) {
      plan.reset_encoder = true;
      plan.force_idr = true;
    }
    return plan;
  }

}  // namespace nvenc
