#ifndef AUTODRRT_COMM_IPC_PTR_HPP_
#define AUTODRRT_COMM_IPC_PTR_HPP_

#include <memory>

namespace autodrrt_comm {

// A shared_ptr whose pointee lives in the publisher's shared memory.
// The custom deleter (installed by the Subscription) releases the block's
// read hold when the last copy in this process dies. Subscribers must
// treat the object as read-only (like Apollo Arena's reader mapping);
// the block may be recycled after the last read hold is released.
template <typename MessageT>
using ipc_shared_ptr = std::shared_ptr<MessageT>;

}  // namespace autodrrt_comm

#endif
