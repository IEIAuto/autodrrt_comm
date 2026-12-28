#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

#include "autodrrt_comm/autodrrt_comm.hpp"
#include "autodrrt_comm/diagnostics.hpp"

namespace {
struct Msg {
  uint64_t seq{0};
  std::vector<uint8_t> data;
};
}  // namespace

int main(int argc, char** argv) {
  using namespace autodrrt_comm;
  if (argc < 3) {
    std::fprintf(stderr, "usage: %s <hold_pub|try_pub|fanout_sub|inproc_two> <topic> [va_cap]\n",
                 argv[0]);
    return 2;
  }
  const std::string mode = argv[1];
  const std::string topic = argv[2];
  Options opts;
  opts.block_num = 8;
  opts.block_size = 64 * 1024;
  if (argc >= 4) {
    opts.segment.va_capacity = std::strtoull(argv[3], nullptr, 10);
  }

  try {
    if (mode == "hold_pub") {
      auto pub = create_publisher<Msg>(topic, opts);
      std::puts("READY");
      std::fflush(stdout);
      std::string cmd;
      uint64_t seq = 0;
      while (std::getline(std::cin, cmd)) {
        if (cmd == "send") {
          auto loan = pub->borrow_loaned_message();
          if (!loan) {
            std::puts("EMPTY");
          } else {
            loan->seq = ++seq;
            loan->data.assign(1024, static_cast<uint8_t>(seq & 0xFF));
            pub->publish(std::move(loan));
            std::printf("SENT %llu\n", (unsigned long long)seq);
          }
          std::fflush(stdout);
        } else if (cmd == "quit") {
          break;
        }
      }
      return 0;
    }

    if (mode == "fanout_sub") {
      std::atomic<int> got{0};
      auto sub = create_subscription<Msg>(
          topic,
          [&](const ipc_shared_ptr<const Msg>& m) {
            if (m->data.size() == 1024 &&
                m->data.front() == static_cast<uint8_t>(m->seq & 0xFF)) {
              const int n = got.fetch_add(1) + 1;
              std::printf("GOT %d seq=%llu\n", n, (unsigned long long)m->seq);
              std::fflush(stdout);
            }
          },
          opts);
      std::puts("READY");
      std::fflush(stdout);
      std::string cmd;
      while (std::getline(std::cin, cmd)) {
        if (cmd == "quit") break;
      }
      return 0;
    }

    if (mode == "try_pub") {
      auto pub = create_publisher<Msg>(topic, opts);
      auto loan = pub->borrow_loaned_message();
      if (!loan) return 3;
      loan->seq = 1;
      loan->data.assign(256, 7);
      pub->publish(std::move(loan));
      std::puts("OPENED_OK");
      return 0;
    }

    if (mode == "inproc_two") {
      auto pub1 = create_publisher<Msg>(topic, opts);
      // Same topic second publisher in same process MUST succeed.
      auto pub1_again = create_publisher<Msg>(topic, opts);
      bool rejected = false;
      std::string msg;
      try {
        auto pub2 = create_publisher<Msg>(topic + "_second", opts);
        (void)pub2;
      } catch (const PublishError& e) {
        rejected = true;
        msg = e.what();
      }
      if (!rejected) {
        std::fprintf(stderr, "FAIL: second topic in same process was not rejected\n");
        return 4;
      }
      if (msg.find("Community Edition") == std::string::npos) {
        std::fprintf(stderr, "FAIL: unexpected rejection message: %s\n", msg.c_str());
        return 5;
      }
      // Read-only diagnostics must succeed without consuming topic slot.
      diagnostics::Config cfg;
      if (const char* ns = std::getenv("AUTODRRT_COMM_NAMESPACE")) cfg.comm_namespace = ns;
      auto scan = diagnostics::ReadV1(cfg);
      if (scan.topics.size() != 1) {
        std::fprintf(stderr, "FAIL: expected 1 topic in diagnostics, got %zu\n", scan.topics.size());
        return 6;
      }
      // Release both publishers -> second topic must now succeed.
      pub1_again.reset();
      pub1.reset();
      auto pub2 = create_publisher<Msg>(topic + "_second", opts);
      std::puts("INPROC_OK");
      return 0;
    }
  } catch (const PublishError& e) {
    std::fprintf(stderr, "PUBLISH_ERROR: %s\n", e.what());
    return 10;
  } catch (const std::exception& e) {
    std::fprintf(stderr, "STD_ERROR: %s\n", e.what());
    return 11;
  }
  return 2;
}
