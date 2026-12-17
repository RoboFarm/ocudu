// SPDX-FileCopyrightText: Copyright (C) 2021-2026 Software Radio Systems Limited
// SPDX-FileCopyrightText: Copyright (C) 2026 OCUDU contributors
// SPDX-License-Identifier: BSD-3-Clause-Open-MPI
// Portions of this file may implement 3GPP specifications, which may be subject to additional licensing requirements.

#include "../../../lib/phy/upper/upper_phy_rx_symbol_handler_impl.h"
#include "../support/prach_buffer_test_doubles.h"
#include "../support/resource_grid_test_doubles.h"
#include "uplink_processor_test_doubles.h"
#include "ocudu/adt/format.h"
#include "ocudu/ocudulog/ocudulog.h"
#include "ocudu/phy/support/prach_buffer_context.h"
#include "ocudu/phy/upper/upper_phy_factories.h"
#include <gtest/gtest.h>

using namespace ocudu;

namespace {

class UpperPhyRxSymbolHandlerFixture : public ::testing::Test
{
protected:
  static constexpr slot_point test_slot = {0, 0, 0};

  std::unique_ptr<rx_buffer_pool_controller> rm_buffer_pool;
  uplink_processor_spy*                      ul_proc_spy;
  uplink_processor_spy*                      default_ul_proc_spy;
  std::unique_ptr<uplink_processor_pool>     ul_processor_pool;
  upper_phy_rx_symbol_handler_impl           rx_handler;
  std::unique_ptr<prach_buffer_pool>         prach_pool;
  resource_grid_dummy                        rg;
  shared_resource_grid_spy                   shared_rg;

  void handle_prach_symbol()
  {
    prach_buffer_context prach_context;
    prach_context.sector = 0;
    prach_context.slot   = test_slot;

    rx_handler.handle_rx_prach_window(prach_context, prach_pool->get());
  }

  void handle_grid_symbol()
  {
    static constexpr unsigned start_symbol_index = 1;
    static constexpr unsigned nof_symbols        = 2;

    // Uplink processor gets called on the last symbol allocated in this PDU.
    for (unsigned i = start_symbol_index, e = start_symbol_index + nof_symbols; i != e; ++i) {
      upper_phy_rx_symbol_context ctx = {};
      ctx.symbol                      = i;
      ctx.slot                        = test_slot;
      rx_handler.handle_rx_symbol(ctx, shared_rg.get_grid(), true);
    }
  }

  UpperPhyRxSymbolHandlerFixture() :
    rm_buffer_pool(create_rx_buffer_pool(rx_buffer_pool_config{16, 2, 2, 16})),
    ul_processor_pool(create_ul_processor_pool()),
    rx_handler(ul_processor_pool->get_slot_processor_pool()),
    prach_pool(create_spy_prach_buffer_pool()),
    shared_rg(rg)
  {
    ocudulog::fetch_basic_logger("TEST").set_level(ocudulog::basic_levels::warning);
    ocudulog::init();
  }

  std::unique_ptr<uplink_processor_pool> create_ul_processor_pool()
  {
    auto default_ul_proc = std::make_unique<uplink_processor_spy>();
    auto ul_proc         = std::make_unique<uplink_processor_spy>();
    ul_proc_spy          = ul_proc.get();
    default_ul_proc_spy  = default_ul_proc.get();

    uplink_processor_pool_config config_pool;
    config_pool.ul_processors.emplace_back();
    uplink_processor_pool_config::uplink_processor_set& info = config_pool.ul_processors.back();
    info.scs                                                 = subcarrier_spacing::kHz15;
    config_pool.default_processor                            = std::move(default_ul_proc);
    info.procs.push_back(std::move(ul_proc));

    return create_uplink_processor_pool(std::move(config_pool));
  }
};

} // namespace

TEST_F(UpperPhyRxSymbolHandlerFixture, handling_valid_prach_calls_default_uplink_processor)
{
  ASSERT_FALSE(ul_proc_spy->is_process_prach_method_called());
  ASSERT_FALSE(default_ul_proc_spy->is_process_prach_method_called());

  handle_prach_symbol();

  ASSERT_FALSE(ul_proc_spy->is_process_prach_method_called());
  ASSERT_TRUE(default_ul_proc_spy->is_process_prach_method_called());
}

TEST_F(UpperPhyRxSymbolHandlerFixture, handling_valid_pusch_pdu_calls_default_uplink_processor)
{
  ASSERT_EQ(ul_proc_spy->get_on_rx_symbol_count(), 0);
  ASSERT_EQ(ul_proc_spy->get_last_end_symbol_index(), std::numeric_limits<unsigned>::max());
  ASSERT_EQ(default_ul_proc_spy->get_on_rx_symbol_count(), 0);
  ASSERT_EQ(default_ul_proc_spy->get_last_end_symbol_index(), std::numeric_limits<unsigned>::max());

  handle_grid_symbol();

  ASSERT_EQ(ul_proc_spy->get_on_rx_symbol_count(), 0);
  ASSERT_EQ(ul_proc_spy->get_last_end_symbol_index(), std::numeric_limits<unsigned>::max());
  ASSERT_EQ(default_ul_proc_spy->get_on_rx_symbol_count(), 2);
  ASSERT_EQ(default_ul_proc_spy->get_last_end_symbol_index(), 2);
}

TEST_F(UpperPhyRxSymbolHandlerFixture, handling_valid_prach_calls_uplink_processor)
{
  ASSERT_FALSE(ul_proc_spy->is_process_prach_method_called());
  ASSERT_FALSE(default_ul_proc_spy->is_process_prach_method_called());

  ul_processor_pool->get_slot_pdu_repository_pool().get_pdu_slot_repository(test_slot);
  handle_prach_symbol();

  ASSERT_TRUE(ul_proc_spy->is_process_prach_method_called());
  ASSERT_FALSE(default_ul_proc_spy->is_process_prach_method_called());
}

TEST_F(UpperPhyRxSymbolHandlerFixture, handling_valid_pusch_pdu_calls_uplink_processor)
{
  ASSERT_EQ(ul_proc_spy->get_on_rx_symbol_count(), 0);
  ASSERT_EQ(ul_proc_spy->get_last_end_symbol_index(), std::numeric_limits<unsigned>::max());
  ASSERT_EQ(default_ul_proc_spy->get_on_rx_symbol_count(), 0);
  ASSERT_EQ(default_ul_proc_spy->get_last_end_symbol_index(), std::numeric_limits<unsigned>::max());

  ul_processor_pool->get_slot_pdu_repository_pool().get_pdu_slot_repository(test_slot);
  handle_grid_symbol();

  ASSERT_EQ(ul_proc_spy->get_on_rx_symbol_count(), 2);
  ASSERT_EQ(ul_proc_spy->get_last_end_symbol_index(), 2);
  ASSERT_EQ(default_ul_proc_spy->get_on_rx_symbol_count(), 0);
  ASSERT_EQ(default_ul_proc_spy->get_last_end_symbol_index(), std::numeric_limits<unsigned>::max());
}

TEST(UplinkProcessorPoolTest, rejected_slot_keeps_symbol_routing_of_previous_slot)
{
  static constexpr slot_point first_slot = {0, 0, 0};
  // The routing of received symbols repeats every 16 slots.
  const slot_point aliased_slot = first_slot + 16;

  auto default_proc     = std::make_unique<uplink_processor_spy>();
  auto first_proc       = std::make_unique<uplink_processor_spy>();
  auto second_proc      = std::make_unique<uplink_processor_spy>();
  auto default_proc_spy = default_proc.get();
  auto first_proc_spy   = first_proc.get();
  auto second_proc_spy  = second_proc.get();
  second_proc_spy->set_busy(true);

  uplink_processor_pool_config config_pool;
  config_pool.default_processor = std::move(default_proc);
  config_pool.ul_processors.emplace_back();
  config_pool.ul_processors.back().scs = subcarrier_spacing::kHz15;
  config_pool.ul_processors.back().procs.push_back(std::move(first_proc));
  config_pool.ul_processors.back().procs.push_back(std::move(second_proc));
  std::unique_ptr<uplink_processor_pool> pool = create_uplink_processor_pool(std::move(config_pool));
  upper_phy_rx_symbol_handler_impl       rx_handler(pool->get_slot_processor_pool());

  // The first processor accepts the first slot.
  ASSERT_TRUE(pool->get_slot_pdu_repository_pool().get_pdu_slot_repository(first_slot).is_valid());

  // The second processor is busy and rejects the aliased slot.
  ASSERT_FALSE(pool->get_slot_pdu_repository_pool().get_pdu_slot_repository(aliased_slot).is_valid());

  // A late symbol of the first slot reaches the processor that accepted the first slot.
  resource_grid_dummy         rg;
  shared_resource_grid_spy    shared_rg(rg);
  upper_phy_rx_symbol_context ctx = {};
  ctx.slot                        = first_slot;
  ctx.symbol                      = 13;
  rx_handler.handle_rx_symbol(ctx, shared_rg.get_grid(), true);

  ASSERT_EQ(first_proc_spy->get_on_rx_symbol_count(), 1);
  ASSERT_EQ(second_proc_spy->get_on_rx_symbol_count(), 0);
  ASSERT_EQ(default_proc_spy->get_on_rx_symbol_count(), 0);
}
