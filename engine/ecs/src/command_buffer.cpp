#include "strata/ecs/command_buffer.h"

#include "strata/core/assertion.h"

namespace strata::ecs {

void CommandBuffer::clear() noexcept {
    records_.clear();
    payload_.clear();
    pending_count_ = 0;
}

CommandRecord& CommandBuffer::push(CommandKey key, CommandKind kind) {
    STRATA_ASSERT_MSG(records_.size() < 0xffffffffU, "command buffer is full");
    CommandRecord record;
    record.key = key;
    record.sequence = static_cast<std::uint32_t>(records_.size());
    record.kind = kind;
    records_.push_back(record);
    return records_.back();
}

PendingEntity CommandBuffer::record_create(CommandKey key) {
    CommandRecord& record = push(key, CommandKind::create);
    record.pending = pending_count_;
    return PendingEntity{pending_count_++, id_};
}

bool CommandBuffer::resolves_here(const CommandTarget& target) const noexcept {
    return target.pending == no_pending_entity || (target.pending_buffer == id_ && target.pending < pending_count_);
}

void CommandBuffer::record_destroy(CommandKey key, Entity entity) {
    CommandRecord& record = push(key, CommandKind::destroy);
    record.entity = entity;
}

void CommandBuffer::record_add(CommandKey key, CommandTarget target, ComponentId id, const void* bytes,
                               std::uint32_t size) {
    STRATA_ASSERT(id < components_->count());
    STRATA_ASSERT(size == components_->info(id).size);
    STRATA_ASSERT_MSG(resolves_here(target), "a pending entity is used only in the command buffer that created it");
    const std::size_t offset = payload_.size();
    STRATA_ASSERT_MSG(offset + size <= 0xffffffffU, "command payload is full");
    payload_.resize(offset + size);
    if (size > 0) {
        std::memcpy(payload_.data() + offset, bytes, size);
    }
    CommandRecord& record = push(key, CommandKind::add);
    record.component = id;
    record.entity = target.entity;
    record.pending = target.pending;
    record.payload_offset = static_cast<std::uint32_t>(offset);
    record.payload_size = size;
}

void CommandBuffer::record_remove(CommandKey key, CommandTarget target, ComponentId id) {
    STRATA_ASSERT(id < components_->count());
    STRATA_ASSERT_MSG(resolves_here(target), "a pending entity is used only in the command buffer that created it");
    CommandRecord& record = push(key, CommandKind::remove);
    record.component = id;
    record.entity = target.entity;
    record.pending = target.pending;
}

}
