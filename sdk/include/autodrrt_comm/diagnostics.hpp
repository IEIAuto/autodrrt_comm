#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <sys/types.h>
#include <unistd.h>

#include "autodrrt_comm/export.hpp"

namespace autodrrt_comm {
enum class ProcessStatus { Alive, Dead, Unknown };
namespace diagnostics {
inline constexpr uint32_t kApiVersion = 1;
struct Config {
  std::string directory{"/dev/shm"};
  std::string comm_namespace;
  uid_t uid{geteuid()};
  size_t max_topics{256};
  size_t max_blocks{4096};
};
struct Subscriber {
  int slot{}, pid{}, id{};
  bool active{};
  autodrrt_comm::ProcessStatus process{autodrrt_comm::ProcessStatus::Unknown};
};
struct Topic {
  std::string path, name;
  uint64_t device{}, inode{}, blocks{}, block_size{}, mapping_refs{}, borrow_seq{}, drop_count{};
  size_t free_blocks{}, drop_candidates{}, writing_blocks{}, reader_blocks{}, pending_blocks{};
  size_t active_subscribers{}, retired_subscribers{}, dead_subscribers{}, unknown_subscribers{};
  size_t dead_writer_blocks{}, unknown_writer_blocks{}, inconsistent_blocks{};
  bool concurrent{};
  std::vector<Subscriber> subscribers;
  bool NoCandidate() const { return free_blocks == 0 && drop_candidates == 0; }
};
struct Issue { std::string path, reason; };
struct Scan { uint32_t api_version{kApiVersion}; std::vector<Topic> topics; std::vector<Issue> issues; bool truncated{}; };
// Does not acquire leases, map payload, lock shared metadata, or create resources.
// V1 types/entry point are frozen; incompatible future contracts use a new entry point.
AUTODRRT_API Scan ReadV1(const Config& config);
inline Scan Read(const Config& config) { return ReadV1(config); }
} // namespace diagnostics
} // namespace autodrrt_comm
