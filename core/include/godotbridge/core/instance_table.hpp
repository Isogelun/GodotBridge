#pragma once

#include <godotbridge/godotbridge.h>

#include <cstdint>
#include <vector>

namespace gb::core {

class ScriptInstanceBase;

/*
 * 实例句柄表。句柄 = 代次 << 32 | 槽位编号，0 恒为无效。
 * 槽位释放后代次递增，因此卸载脚本或释放节点后，旧句柄无法命中重新挂载的新实例。
 */
class InstanceTable {
public:
    static constexpr GB_InstanceHandle kInvalid = 0;

    GB_InstanceHandle allocate(ScriptInstanceBase *instance);
    /* 返回句柄对应的实例，句柄失效时返回 nullptr。 */
    ScriptInstanceBase *resolve(GB_InstanceHandle handle) const;
    /* 释放句柄。返回它原来对应的实例；句柄无效时返回 nullptr 且不做任何修改。 */
    ScriptInstanceBase *release(GB_InstanceHandle handle);

    size_t live_count() const { return live_; }

    template <typename Visitor>
    void for_each_live(Visitor visitor) const
    {
        for (const Slot &slot : slots_) {
            if (slot.instance != nullptr) {
                visitor(slot.instance);
            }
        }
    }

private:
    struct Slot {
        uint32_t generation = 1;
        ScriptInstanceBase *instance = nullptr;
    };

    std::vector<Slot> slots_;
    std::vector<uint32_t> free_;
    size_t live_ = 0;
};

} // namespace gb::core
