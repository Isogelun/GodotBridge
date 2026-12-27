#include "godotbridge/core/instance_table.hpp"

namespace gb::core {

namespace {

uint64_t slot_index(GB_InstanceHandle handle)
{
    return (handle & 0xFFFFFFFFu) - 1;
}

} // namespace

GB_InstanceHandle InstanceTable::allocate(ScriptInstanceBase *instance)
{
    size_t index = 0;
    if (!free_.empty()) {
        index = free_.back();
        free_.pop_back();
    } else {
        index = slots_.size();
        slots_.emplace_back();
    }
    Slot &slot = slots_[index];
    slot.instance = instance;
    ++live_;
    /* 槽位编号加一，保证句柄不为 0。 */
    return (static_cast<uint64_t>(slot.generation) << 32) | static_cast<uint64_t>(index + 1);
}

ScriptInstanceBase *InstanceTable::resolve(GB_InstanceHandle handle) const
{
    if (handle == kInvalid) {
        return nullptr;
    }
    const uint64_t index = slot_index(handle);
    if (index >= slots_.size()) {
        return nullptr;
    }
    const Slot &slot = slots_[static_cast<size_t>(index)];
    if (slot.instance == nullptr || slot.generation != static_cast<uint32_t>(handle >> 32)) {
        return nullptr;
    }
    return slot.instance;
}

ScriptInstanceBase *InstanceTable::release(GB_InstanceHandle handle)
{
    ScriptInstanceBase *instance = resolve(handle);
    if (instance == nullptr) {
        return nullptr;
    }
    Slot &slot = slots_[static_cast<size_t>(slot_index(handle))];
    slot.instance = nullptr;
    /* 代次溢出时回到 1，不使用 0。 */
    slot.generation = slot.generation == UINT32_MAX ? 1 : slot.generation + 1;
    free_.push_back(static_cast<uint32_t>(slot_index(handle)));
    --live_;
    return instance;
}

} // namespace gb::core
