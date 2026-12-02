#include "strata/core/aligned_block.h"

#include <cstddef>
#include <new>
#include <utility>

#include "strata/core/assertion.h"

namespace strata::core {

AlignedBlock::AlignedBlock(std::size_t size, std::size_t alignment) noexcept
    : size_(size), alignment_(alignment) {
    STRATA_ASSERT(is_power_of_two(alignment));
    STRATA_ASSERT(size > 0);
    const std::size_t effective = alignment < alignof(std::max_align_t) ? alignof(std::max_align_t) : alignment;
    alignment_ = effective;
    data_ = static_cast<std::byte*>(::operator new(size, std::align_val_t{effective}, std::nothrow));
}

AlignedBlock::~AlignedBlock() { release(); }

AlignedBlock::AlignedBlock(AlignedBlock&& other) noexcept
    : data_(std::exchange(other.data_, nullptr)),
      size_(std::exchange(other.size_, 0)),
      alignment_(std::exchange(other.alignment_, 0)) {}

AlignedBlock& AlignedBlock::operator=(AlignedBlock&& other) noexcept {
    if (this != &other) {
        release();
        data_ = std::exchange(other.data_, nullptr);
        size_ = std::exchange(other.size_, 0);
        alignment_ = std::exchange(other.alignment_, 0);
    }
    return *this;
}

void AlignedBlock::release() noexcept {
    if (data_ != nullptr) {
        ::operator delete(data_, std::align_val_t{alignment_});
        data_ = nullptr;
    }
}

}
