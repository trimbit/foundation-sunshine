/**
 * @file tests/unit/test_nvenc_version.cpp
 * @brief Tests for runtime NVENC SDK version selection.
 */

#include "src/nvenc/nvenc_rate_control.h"
#include "src/nvenc/nvenc_version.h"

#include <cstdint>

#include <gtest/gtest.h>

namespace {

  TEST(NvencVersionTest, DecodesPackedDriverVersion) {
    EXPECT_EQ(nvenc::decode_nvenc_driver_version((11U << 4U) | 0U), 1100U);
    EXPECT_EQ(nvenc::decode_nvenc_driver_version((13U << 4U) | 1U), 1301U);
  }

  TEST(NvencVersionTest, SelectsNewestCompatibleSdk) {
    const auto &versions = nvenc::supported_nvenc_sdk_versions;
    ASSERT_FALSE(versions.empty());

    for (std::size_t index = 0; index < versions.size(); ++index) {
      const auto version_number = nvenc::nvenc_sdk_version_number(versions[index]);
      EXPECT_EQ(nvenc::select_nvenc_sdk_version(version_number), versions[index]);

      if (index + 1 < versions.size()) {
        EXPECT_EQ(nvenc::select_nvenc_sdk_version(version_number - 1), versions[index + 1]);
      }
    }

    const auto oldest_version = nvenc::nvenc_sdk_version_number(versions.back());
    EXPECT_EQ(nvenc::select_nvenc_sdk_version(oldest_version - 1), nvenc::nvenc_sdk_version::unsupported);
    EXPECT_EQ(nvenc::select_nvenc_sdk_version(9999U), versions.front());
  }

  TEST(NvencRateControlTest, ScalesVbvAndResetsOnBitrateIncrease) {
    // Reproduces H.264/HEVC/AV1 dynamic bitrate raise from 10 Mbps (120fps VBV) -> 80 Mbps in VBR mode.
    const auto raise_plan = nvenc::plan_bitrate_reconfigure(80000, 10000000U, 83333U, true);
    EXPECT_EQ(raise_plan.average_bitrate_bps, 80000000U);
    EXPECT_EQ(raise_plan.max_bitrate_bps, 120000000U);
    EXPECT_TRUE(raise_plan.update_vbv);
    EXPECT_EQ(raise_plan.vbv_buffer_size_bits, 666664U);
    EXPECT_TRUE(raise_plan.reset_encoder);
    EXPECT_TRUE(raise_plan.force_idr);

    // Bitrate decrease scales VBV down with a 100 Kbit floor and avoids forcing encoder reset.
    const auto drop_plan = nvenc::plan_bitrate_reconfigure(2000, 20000000U, 333333U, false);
    EXPECT_EQ(drop_plan.average_bitrate_bps, 2000000U);
    EXPECT_EQ(drop_plan.max_bitrate_bps, 2000000U);
    EXPECT_TRUE(drop_plan.update_vbv);
    EXPECT_EQ(drop_plan.vbv_buffer_size_bits, 100000U);
    EXPECT_FALSE(drop_plan.reset_encoder);
    EXPECT_FALSE(drop_plan.force_idr);

    // Zero VBV / zero previous bitrate safely skips division and keeps existing VBV untouched.
    const auto zero_vbv = nvenc::plan_bitrate_reconfigure(50000, 0U, 0U, true);
    EXPECT_FALSE(zero_vbv.update_vbv);
    EXPECT_EQ(zero_vbv.vbv_buffer_size_bits, 0U);
  }

}  // namespace
