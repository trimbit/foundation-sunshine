/**
 * @file src/nvenc/nvenc_rate_control.h
 * @brief Shared NVENC bitrate/VBV reconfiguration planning helpers.
 */
#pragma once

#include <algorithm>
#include <cstdint>
#include <limits>

namespace nvenc {

  inline constexpr std::uint64_t kMinLowBitrateVbvBits = 250000ULL;
  inline constexpr std::uint64_t kMaxAutoVbrVbvBits = 16000000ULL;

  /**
   * @brief Compute initial NVENC VBV buffer size in bits.
   *
   * Single-frame VBV (`bitrate / fps`) works at high LAN bitrates (50~150 Mbps) but crushes
   * low-bitrate / high-FPS streams (e.g. 2~5 Mbps @ 60~120fps -> 2~10 KB per window).
   * In VBR mode, provide at least a 0.5s burst window (clamped to [250 Kbits, 16 Mbits])
   * while preserving any larger explicit `vbv_percentage_increase`. In CBR mode, preserve
   * tight single-frame budgeting at high bitrates with a 250 Kbit low-bitrate floor.
   */
  [[nodiscard]] inline std::uint32_t
  compute_initial_vbv_buffer_size_bits(
    int bitrate_kbps,
    double effective_fps,
    int vbv_percentage_increase,
    bool is_vbr
  ) noexcept {
    if (bitrate_kbps <= 0) {
      return 0U;
    }

    const double safe_fps = (effective_fps > 1.0) ? effective_fps : 60.0;
    const std::uint64_t bitrate_bps = static_cast<std::uint64_t>(bitrate_kbps) * 1000ULL;
    std::uint64_t vbv_bits = static_cast<std::uint64_t>(static_cast<double>(bitrate_bps) / safe_fps);
    if (vbv_percentage_increase > 0) {
      vbv_bits += (vbv_bits * static_cast<std::uint64_t>(vbv_percentage_increase)) / 100ULL;
    }

    if (is_vbr) {
      const std::uint64_t vbr_target_bits = std::clamp<std::uint64_t>(
        bitrate_bps / 2ULL,
        kMinLowBitrateVbvBits,
        kMaxAutoVbrVbvBits);
      vbv_bits = std::max(vbv_bits, vbr_target_bits);
    }
    else {
      vbv_bits = std::max(vbv_bits, kMinLowBitrateVbvBits);
    }

    return static_cast<std::uint32_t>(
      std::min<std::uint64_t>(vbv_bits, std::numeric_limits<std::uint32_t>::max()));
  }

  /**
   * @brief Choose NVENC lowDelayKeyFrameScale: allow 2x keyframe burst in VBR so initial
   *        and recovery IDR frames converge cleanly instead of starving at 1x P-frame size.
   */
  [[nodiscard]] inline std::uint8_t
  compute_low_delay_keyframe_scale(bool is_vbr) noexcept {
    return is_vbr ? 2U : 1U;
  }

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
