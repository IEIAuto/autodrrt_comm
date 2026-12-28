#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

#include "autodrrt_comm/autodrrt_comm.hpp"
#include "autodrrt_comm/diagnostics.hpp"
#include "autodrrt_comm/metrics.hpp"

namespace {
struct PublicMessage {
  uint64_t seq{0};
  std::string tag;
  std::vector<uint8_t> payload;
};
}  // namespace

int main() {
  using namespace autodrrt_comm;
  Options opts;
  opts.block_num = 8;
  opts.block_size = 64 * 1024;
  opts.overflow = OverflowPolicy::DROP_OLDEST;

  const std::string topic = "/public_sdk/smoke";
  std::atomic<int> received{0};
  std::atomic<int> bad{0};

  auto sub = create_subscription<PublicMessage>(
      topic,
      [&](const ipc_shared_ptr<const PublicMessage>& msg) {
        if (msg->tag != "autodrrt_zero_copy" || msg->payload.size() != 4096 ||
            msg->payload.front() != static_cast<uint8_t>(msg->seq & 0xFF) ||
            msg->payload.back() != static_cast<uint8_t>((msg->seq + 7) & 0xFF)) {
          bad.fetch_add(1);
        }
        received.fetch_add(1);
      },
      opts);

  auto pub = create_publisher<PublicMessage>(topic, opts);
  for (uint64_t i = 1; i <= 20; ++i) {
    auto loan = pub->borrow_loaned_message();
    if (!loan) {
      std::fprintf(stderr, "borrow failed at %llu\n", (unsigned long long)i);
      return 1;
    }
    loan->seq = i;
    loan->tag = "autodrrt_zero_copy";
    loan->payload.resize(4096, static_cast<uint8_t>(i & 0xFF));
    loan->payload.back() = static_cast<uint8_t>((i + 7) & 0xFF);
    pub->publish(std::move(loan));
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }

  for (int i = 0; i < 200 && received.load() < 20; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }

  diagnostics::Config cfg;
  if (const char* ns = std::getenv("AUTODRRT_COMM_NAMESPACE")) {
    cfg.comm_namespace = ns;
  }
  auto scan = diagnostics::ReadV1(cfg);
  if (scan.api_version != 1 || scan.topics.size() != 1 ||
      scan.topics[0].name != topic) {
    std::fprintf(stderr, "diagnostics mismatch: topics=%zu\n",
                 scan.topics.size());
    return 2;
  }

  if (received.load() != 20 || bad.load() != 0) {
    std::fprintf(stderr, "received=%d bad=%d drops=%llu\n", received.load(),
                 bad.load(), (unsigned long long)pub->DropCount());
    return 3;
  }
  std::printf("PASS public_sdk received=%d bad=%d drops=%llu\n",
              received.load(), bad.load(),
              (unsigned long long)pub->DropCount());
  return 0;
}
