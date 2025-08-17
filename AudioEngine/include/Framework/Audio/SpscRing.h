#pragma once
#include <array>
#include <atomic>

namespace base::audio {

template <class T, size_t CapacityPow2>
class SpscRing {
  static_assert((CapacityPow2 & (CapacityPow2 - 1)) == 0,
                "Capacity must be a power of two");

 public:
  bool push(const T& v) noexcept {
    size_t h = head_.load(std::memory_order_relaxed);
    size_t n = (h + 1) & mask_;
    if (n == tail_.load(std::memory_order_acquire)) return false;
    buf_[h] = v;
    head_.store(n, std::memory_order_release);
    return true;
  }
  bool pop(T& out) noexcept {
    size_t t = tail_.load(std::memory_order_relaxed);
    if (t == head_.load(std::memory_order_acquire)) return false;
    out = buf_[t];
    tail_.store((t + 1) & mask_, std::memory_order_release);
    return true;
  }

 private:
  static constexpr size_t mask_ = CapacityPow2 - 1;
  std::array<T, CapacityPow2> buf_{};
  std::atomic<size_t> head_{0}, tail_{0};
};

}  // namespace audio