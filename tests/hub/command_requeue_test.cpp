/// @file command_requeue_test.cpp
/// @brief A movement command whose whole exchange got no answer is queued again after a pause (ADR 0173).

#include "decisions_status.h"
#include "proto_timing.h"

#include "hub_operations_fixture.h"

#include <gtest/gtest.h>

#include <cstring>

using namespace esphome::home_io_control;
using namespace hub_operations_test;

namespace {

constexpr const char *ID = "ABC123";

void queue_reply(MockRadio &radio, const IoFrame &reply) {
  uint8_t raw[64];
  RadioRxPacket pkt{};
  pkt.len = serialize(reply, raw, sizeof(raw));
  memcpy(pkt.data, raw, pkt.len);
  pkt.freq_hz = FREQ_CH2;
  radio.queue_rx(pkt);
}

/// A hub with one cover, a radio that has nothing to say, and a clock the test drives.
struct Fixture {
  Fixture() { setup_cover_component(hub, radio); }

  /// Run every queued operation, as the loop does one by one.
  void run_queue() {
    while (!hub.op_queue_.empty())
      hub.process_pending_operation_();
  }

  /// Let the pending re-queue come due; @return how many timers fired.
  size_t wait_for_requeue() {
    return esphome::test_scheduler::run_until(esphome::test_clock::peek_ms() + hub.last_timeout_ms_);
  }

  esphome::test_clock::ManualClock clock;
  test::TestableHub hub;
  MockRadio radio;
};

}  // namespace

TEST(CommandRequeue, ASilentPositionCommandIsQueuedAgainAfterTheFirstPause) {
  Fixture f;
  f.hub.queue_set_device_position(ID, 40);

  f.run_queue();

  EXPECT_TRUE(f.hub.op_queue_.empty()) << "the command is waiting on its timer, not in the queue";
  EXPECT_EQ(f.hub.last_timeout_ms_, COMMAND_RETRY_DELAYS_MS[0]);
  EXPECT_EQ(f.wait_for_requeue(), 1u);
  ASSERT_EQ(f.hub.op_queue_.size(), 1u);
  EXPECT_EQ(f.hub.op_queue_.front().type, PendingOperationType::SET_POSITION);
  EXPECT_EQ(f.hub.op_queue_.front().device_id, ID);
  EXPECT_EQ(f.hub.op_queue_.front().position, 40);
  EXPECT_EQ(f.hub.op_queue_.front().attempt, 1u);
}

TEST(CommandRequeue, TheSecondPauseIsLongerAndTheCommandIsThenGivenUp) {
  Fixture f;
  f.hub.queue_set_device_position(ID, 40);

  f.run_queue();
  ASSERT_EQ(f.wait_for_requeue(), 1u);
  f.run_queue();

  EXPECT_EQ(f.hub.last_timeout_ms_, COMMAND_RETRY_DELAYS_MS[1]);
  ASSERT_EQ(f.wait_for_requeue(), 1u);
  EXPECT_EQ(f.hub.op_queue_.front().attempt, 2u);
  f.run_queue();

  EXPECT_TRUE(f.hub.op_queue_.empty());
  EXPECT_EQ(esphome::test_scheduler::run_until(esphome::test_clock::peek_ms() + 60000), 0u)
      << "after COMMAND_RETRY_MAX re-queues nothing is scheduled any more";
}

TEST(CommandRequeue, ACommandTheDeviceAnsweredIsNotQueuedAgain) {
  Fixture f;
  queue_reply(f.radio, build_status_response(f.hub.node_id_));
  f.hub.queue_set_device_position(ID, 40);

  f.run_queue();

  EXPECT_EQ(esphome::test_scheduler::run_until(esphome::test_clock::peek_ms() + 60000), 0u);
  EXPECT_TRUE(f.hub.op_queue_.empty());
}

TEST(CommandRequeue, ACommandTheDeviceRefusedIsNotQueuedAgain) {
  Fixture f;
  queue_reply(f.radio, build_error_response(f.hub.node_id_, RESULT_NO_EXECUTION));
  f.hub.queue_set_device_position(ID, 40);

  f.run_queue();

  EXPECT_EQ(esphome::test_scheduler::run_until(esphome::test_clock::peek_ms() + 60000), 0u)
      << "a refusal would fail the same way again";
}

TEST(CommandRequeue, ANewerCommandForTheSameDeviceCancelsThePendingRequeue) {
  Fixture f;
  f.hub.queue_set_device_position(ID, 40);
  f.run_queue();
  ASSERT_EQ(f.hub.last_timeout_ms_, COMMAND_RETRY_DELAYS_MS[0]);

  f.hub.queue_device_command(ID, CoverCommand::STOP);

  EXPECT_EQ(esphome::test_scheduler::run_until(esphome::test_clock::peek_ms() + 60000), 0u)
      << "a stale position must never run after the STOP that followed it";
}

TEST(CommandRequeue, ASilentNamedCommandIsQueuedAgainWithoutItsTicket) {
  Fixture f;
  const uint32_t ticket = f.hub.queue_device_command(ID, CoverCommand::STOP);
  ASSERT_NE(ticket, 0u);

  f.run_queue();
  ASSERT_EQ(f.wait_for_requeue(), 1u);

  ASSERT_EQ(f.hub.op_queue_.size(), 1u);
  EXPECT_EQ(f.hub.op_queue_.front().type, PendingOperationType::DEVICE_COMMAND);
  EXPECT_EQ(f.hub.op_queue_.front().command, CoverCommand::STOP);
  EXPECT_EQ(f.hub.op_queue_.front().ticket, 0u) << "the operation was reported with its first try";
}
