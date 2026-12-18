// SPDX-FileCopyrightText: Copyright (C) 2021-2026 Software Radio Systems Limited
// SPDX-FileCopyrightText: Copyright (C) 2026 OCUDU contributors
// SPDX-License-Identifier: BSD-3-Clause-Open-MPI
// Portions of this file may implement 3GPP specifications, which may be subject to additional licensing requirements.

#include "ocudu/phy/support/support_factories.h"
#include "ocudu/phy/upper/channel_processors/prach/factories.h"
#include "ocudu/phy/upper/channel_processors/prach/prach_detector.h"
#include "ocudu/phy/upper/channel_processors/prach/prach_detector_phy_validator.h"
#include "ocudu/phy/upper/channel_processors/prach/prach_generator.h"
#include "ocudu/ran/prach/prach_preamble_information.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <gtest/gtest.h>
#include <optional>
#include <random>

using namespace ocudu;

namespace {

struct test_case {
  prach_format_type        format;
  prach_subcarrier_spacing ra_scs;
  unsigned                 zero_correlation_zone;
  unsigned                 nof_rx_ports;
};

/// Preambles that use the first, an intermediate and the last cyclic shift of a root sequence in format 0 with ZCZ 10.
constexpr std::array<unsigned, 5> preamble_indices = {0, 5, 10, 51, 62};

class prach_detector_generic_fixture : public ::testing::TestWithParam<test_case>
{
protected:
  void SetUp() override
  {
    const test_case& test = GetParam();
    auto valid = validate_prach_detector_phy(test.format, test.ra_scs, test.zero_correlation_zone, test.nof_rx_ports);
    ASSERT_TRUE(valid.has_value());

    std::shared_ptr<dft_processor_factory> dft_factory = create_dft_processor_factory_fftw_fast();
    if (dft_factory == nullptr) {
      dft_factory = create_dft_processor_factory_generic();
    }
    ASSERT_NE(dft_factory, nullptr);

    std::shared_ptr<prach_generator_factory> generator_factory = create_prach_generator_factory_sw();
    generator                                                  = generator_factory->create();
    detector = create_prach_detector_factory_sw(dft_factory, generator_factory)->create();
    buffer   = is_long_preamble(test.format) ? create_prach_buffer_long(test.nof_rx_ports, 1)
                                             : create_prach_buffer_short(test.nof_rx_ports, 1, 1);
    ASSERT_NE(buffer, nullptr);
  }

  /// Detects a preamble that arrives with the given delay and SNR. Only noise is present if the preamble is not set.
  prach_detection_result detect(std::optional<unsigned> preamble_index, double delay_s, float snr_dB)
  {
    const test_case&           test = GetParam();
    prach_preamble_information info = is_long_preamble(test.format)
                                          ? get_prach_preamble_long_info(test.format)
                                          : get_prach_preamble_short_info(test.format, test.ra_scs, false);

    span<const cf_t> sequence;
    if (preamble_index.has_value()) {
      sequence = generator->generate({.format                = test.format,
                                      .root_sequence_index   = 0,
                                      .preamble_index        = *preamble_index,
                                      .restricted_set        = restricted_set_config::UNRESTRICTED,
                                      .zero_correlation_zone = test.zero_correlation_zone});
    }

    float                           amplitude = std::pow(10.0F, snr_dB / 20.0F);
    std::normal_distribution<float> noise(0.0F, std::sqrt(0.5F));
    for (unsigned i_port = 0; i_port != test.nof_rx_ports; ++i_port) {
      for (unsigned i_symbol = 0; i_symbol != info.nof_symbols; ++i_symbol) {
        span<cbf16_t> symbol = buffer->get_symbol(i_port, 0, 0, i_symbol);
        for (unsigned i_re = 0, nof_re = symbol.size(); i_re != nof_re; ++i_re) {
          cf_t sample = {noise(rgen), noise(rgen)};
          if (!sequence.empty()) {
            // A delay is a linear phase ramp across the sequence.
            double freq_Hz = (static_cast<double>(i_re) - static_cast<double>(nof_re / 2)) * ra_scs_to_Hz(info.scs);
            sample += amplitude * sequence[i_re] *
                      std::polar(1.0F, static_cast<float>(-2.0 * M_PI * std::remainder(freq_Hz * delay_s, 1.0)));
          }
          symbol[i_re] = to_cbf16(sample);
        }
      }
    }

    return detector->detect(*buffer,
                            {.root_sequence_index   = 0,
                             .format                = test.format,
                             .restricted_set        = restricted_set_config::UNRESTRICTED,
                             .zero_correlation_zone = test.zero_correlation_zone,
                             .start_preamble_index  = 0,
                             .nof_preamble_indices  = 64,
                             .ra_scs                = test.ra_scs,
                             .nof_rx_ports          = test.nof_rx_ports,
                             .slot                  = slot_point(0, 0, 0)});
  }

  static const prach_detection_result::preamble_indication* find(const prach_detection_result& result, unsigned index)
  {
    const auto* it = std::find_if(result.preambles.begin(), result.preambles.end(), [index](const auto& preamble) {
      return preamble.preamble_index == index;
    });
    return (it != result.preambles.end()) ? &*it : nullptr;
  }

  std::mt19937                     rgen{1234};
  std::unique_ptr<prach_generator> generator;
  std::unique_ptr<prach_detector>  detector;
  std::unique_ptr<prach_buffer>    buffer;
};

class prach_detector_generic_long_fixture : public prach_detector_generic_fixture
{};

} // namespace

TEST_P(prach_detector_generic_long_fixture, early_preamble_is_detected_with_zero_timing_advance)
{
  for (float snr_dB : {10.0F, 30.0F, 50.0F}) {
    for (double delay_us : {-0.3, -0.6, -0.76, -0.82, -1.2, -1.6, -2.0}) {
      for (unsigned index : preamble_indices) {
        prach_detection_result result   = detect(index, delay_us * 1e-6, snr_dB);
        const auto*            preamble = find(result, index);
        ASSERT_NE(preamble, nullptr) << "preamble=" << index << " delay_us=" << delay_us << " snr_dB=" << snr_dB;
        EXPECT_EQ(preamble->time_advance.to_seconds(), 0.0);
        EXPECT_NEAR(preamble->preamble_power_dB, result.rssi_dB, 5.0F);
      }
    }
  }
}

TEST_P(prach_detector_generic_long_fixture, preamble_beyond_the_early_limit_is_not_detected)
{
  for (unsigned index : preamble_indices) {
    prach_detection_result result   = detect(index, -8e-6, 30.0F);
    const auto*            preamble = find(result, index);
    // Only a sidelobe of the correlation peak, far below the received power, can exceed the threshold.
    if (preamble != nullptr) {
      EXPECT_LT(preamble->preamble_power_dB, result.rssi_dB - 15.0F) << "preamble=" << index;
    }
  }
}

TEST_P(prach_detector_generic_fixture, delayed_preamble_reports_its_timing_advance)
{
  for (float snr_dB : {10.0F, 30.0F}) {
    for (double delay_fraction : {0.0, 0.1, 0.3, 0.6}) {
      for (unsigned index : preamble_indices) {
        // The maximum timing advance in the result is 80% of the detection window.
        double                 max_s    = detect(std::nullopt, 0.0, 0.0F).time_advance_max.to_seconds();
        double                 delay_s  = delay_fraction * max_s;
        prach_detection_result result   = detect(index, delay_s, snr_dB);
        const auto*            preamble = find(result, index);
        ASSERT_NE(preamble, nullptr) << "preamble=" << index << " delay_s=" << delay_s << " snr_dB=" << snr_dB;
        // The metric of the samples next to the correlation peak can exceed the metric of the peak.
        EXPECT_NEAR(preamble->time_advance.to_seconds(), delay_s, 2.0 * result.time_resolution.to_seconds());
        EXPECT_GE(preamble->time_advance.to_seconds(), 0.0);
      }
    }
  }
}

TEST_P(prach_detector_generic_fixture, noise_rarely_triggers_a_detection)
{
  static constexpr unsigned nof_occasions = 1000;

  unsigned nof_false_alarms = 0;
  for (unsigned i_occasion = 0; i_occasion != nof_occasions; ++i_occasion) {
    nof_false_alarms += detect(std::nullopt, 0.0, 0.0F).preambles.empty() ? 0 : 1;
  }

  // The target false alarm probability is 0.1%, as per TS 38.104, Section 8.4.1.1.
  EXPECT_LE(nof_false_alarms, 6);
}

static const std::vector<test_case> long_cases = {
    {prach_format_type::zero, prach_subcarrier_spacing::kHz1_25, 10, 1},
    {prach_format_type::zero, prach_subcarrier_spacing::kHz1_25, 10, 2},
    {prach_format_type::zero, prach_subcarrier_spacing::kHz1_25, 10, 4},
    {prach_format_type::zero, prach_subcarrier_spacing::kHz1_25, 0, 1},
    {prach_format_type::zero, prach_subcarrier_spacing::kHz1_25, 12, 1}};

INSTANTIATE_TEST_SUITE_P(long_formats, prach_detector_generic_long_fixture, ::testing::ValuesIn(long_cases));
INSTANTIATE_TEST_SUITE_P(long_formats, prach_detector_generic_fixture, ::testing::ValuesIn(long_cases));
INSTANTIATE_TEST_SUITE_P(short_formats,
                         prach_detector_generic_fixture,
                         ::testing::Values(test_case{prach_format_type::B4, prach_subcarrier_spacing::kHz30, 14, 1},
                                           test_case{prach_format_type::B4, prach_subcarrier_spacing::kHz30, 14, 4}));
