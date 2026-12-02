#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <vector>

#include "strata/ecs/command_key.h"
#include "strata/ecs/component.h"
#include "strata/ecs/entity.h"
#include "strata/ecs/type_registry.h"

namespace strata::ecs {

inline constexpr std::uint32_t no_pending_entity = 0xffffffffU;

struct PendingEntity {
    std::uint32_t local_index = no_pending_entity;
    std::uint32_t buffer_id = 0;
};

struct CommandTarget {
    Entity entity = null_entity;
    std::uint32_t pending = no_pending_entity;
    std::uint32_t pending_buffer = 0;

    CommandTarget(Entity live) noexcept : entity(live) {}
    CommandTarget(PendingEntity created) noexcept : pending(created.local_index), pending_buffer(created.buffer_id) {}
};

enum class CommandKind : std::uint8_t { create, destroy, add, remove };

struct CommandRecord {
    CommandKey key;
    std::uint32_t sequence = 0;
    CommandKind kind = CommandKind::create;
    ComponentId component = invalid_type_id;
    Entity entity = null_entity;
    std::uint32_t pending = no_pending_entity;
    std::uint32_t payload_offset = 0;
    std::uint32_t payload_size = 0;
};

class CommandBuffer {
public:
    class Recorder {
    public:
        template <Component... Ts>
        PendingEntity create(const Ts&... values) {
            const PendingEntity created = buffer_->record_create(key_);
            (buffer_->record_add(key_, created, buffer_->components_->require<Ts>(), &values,
                                 type_info_of<Ts>().size),
             ...);
            return created;
        }

        void destroy(Entity entity) { buffer_->record_destroy(key_, entity); }

        template <Component T>
        void add(CommandTarget target, const T& value = T{}) {
            buffer_->record_add(key_, target, buffer_->components_->require<T>(), &value, type_info_of<T>().size);
        }

        template <Component T>
        void remove(CommandTarget target) {
            buffer_->record_remove(key_, target, buffer_->components_->require<T>());
        }

        void add_bytes(CommandTarget target, ComponentId id, const void* bytes) {
            buffer_->record_add(key_, target, id, bytes, buffer_->components_->info(id).size);
        }

        void remove_id(CommandTarget target, ComponentId id) { buffer_->record_remove(key_, target, id); }

    private:
        friend class CommandBuffer;

        Recorder(CommandBuffer& buffer, CommandKey key) noexcept : buffer_(&buffer), key_(key) {}

        CommandBuffer* buffer_;
        CommandKey key_;
    };

    explicit CommandBuffer(const TypeRegistry& components, std::uint32_t id = 0) noexcept
        : components_(&components), id_(id) {}

    Recorder at(CommandKey key) noexcept { return Recorder(*this, key); }

    std::uint32_t id() const noexcept { return id_; }
    void clear() noexcept;
    bool empty() const noexcept { return records_.empty(); }
    std::size_t size() const noexcept { return records_.size(); }
    std::uint32_t pending_count() const noexcept { return pending_count_; }
    std::span<const CommandRecord> records() const noexcept { return records_; }
    std::span<const std::byte> payload(const CommandRecord& record) const noexcept {
        return std::span<const std::byte>(payload_).subspan(record.payload_offset, record.payload_size);
    }
    const TypeRegistry& components() const noexcept { return *components_; }

private:
    PendingEntity record_create(CommandKey key);
    void record_destroy(CommandKey key, Entity entity);
    void record_add(CommandKey key, CommandTarget target, ComponentId id, const void* bytes, std::uint32_t size);
    void record_remove(CommandKey key, CommandTarget target, ComponentId id);
    CommandRecord& push(CommandKey key, CommandKind kind);
    bool resolves_here(const CommandTarget& target) const noexcept;

    const TypeRegistry* components_;
    std::vector<CommandRecord> records_;
    std::vector<std::byte> payload_;
    std::uint32_t pending_count_ = 0;
    std::uint32_t id_ = 0;
};

}
