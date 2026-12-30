#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace drakengard
{
    class NativeIopRam
    {
    public:
        static constexpr uint32_t kSize = 0x200000u;
        static constexpr uint32_t kAllocationStart = 0x20000u;

        NativeIopRam() noexcept { reset(); }

        void reset() noexcept
        {
            m_bytes.fill(0);
            m_freeCount = 1;
            m_free[0] = {kAllocationStart, kSize - kAllocationStart};
            m_allocated.fill({});
        }

        uint32_t allocate(uint32_t size, uint32_t alignment = 16u) noexcept
        {
            if (size == 0 || alignment == 0 || alignment > 0x10000u ||
                (alignment & (alignment - 1u)) != 0 || activeCount() == m_allocated.size())
                return 0;
            for (size_t i = 0; i < m_freeCount; ++i)
            {
                const uint64_t begin = m_free[i].address;
                const uint64_t aligned = (begin + alignment - 1u) & ~(static_cast<uint64_t>(alignment) - 1u);
                const uint64_t end = aligned + size;
                const uint64_t blockEnd = begin + m_free[i].size;
                if (end > blockEnd || end > kSize)
                    continue;
                const Block old = m_free[i];
                const Block before{old.address, static_cast<uint32_t>(aligned - begin)};
                const Block after{static_cast<uint32_t>(end), static_cast<uint32_t>(blockEnd - end)};
                if (before.size && after.size)
                {
                    if (m_freeCount == m_free.size()) return 0;
                    for (size_t j = m_freeCount; j > i + 1; --j) m_free[j] = m_free[j - 1];
                    m_free[i] = before;
                    m_free[i + 1] = after;
                    ++m_freeCount;
                }
                else if (before.size) m_free[i] = before;
                else if (after.size) m_free[i] = after;
                else
                {
                    for (size_t j = i + 1; j < m_freeCount; ++j) m_free[j - 1] = m_free[j];
                    --m_freeCount;
                }
                for (auto &entry : m_allocated)
                    if (entry.size == 0) { entry = {static_cast<uint32_t>(aligned), size}; break; }
                return static_cast<uint32_t>(aligned);
            }
            return 0;
        }

        bool freeBlock(uint32_t address) noexcept
        {
            if (address < kAllocationStart || address >= kSize) return false;
            size_t allocation = m_allocated.size();
            for (size_t i = 0; i < m_allocated.size(); ++i)
                if (m_allocated[i].size && m_allocated[i].address == address) { allocation = i; break; }
            if (allocation == m_allocated.size() || m_freeCount == m_free.size()) return false;
            const Block released = m_allocated[allocation];
            size_t pos = 0;
            while (pos < m_freeCount && m_free[pos].address < address) ++pos;
            for (size_t i = m_freeCount; i > pos; --i) m_free[i] = m_free[i - 1];
            m_free[pos] = released;
            ++m_freeCount;
            m_allocated[allocation] = {};
            for (size_t i = 0; i + 1 < m_freeCount;)
            {
                if (static_cast<uint64_t>(m_free[i].address) + m_free[i].size == m_free[i + 1].address)
                {
                    m_free[i].size += m_free[i + 1].size;
                    for (size_t j = i + 2; j < m_freeCount; ++j) m_free[j - 1] = m_free[j];
                    --m_freeCount;
                }
                else ++i;
            }
            return true;
        }

        bool contains(uint32_t address, size_t size) const noexcept
        {
            uint64_t physical = address;
            if (address >= 0x80000000u && address < 0xa0000000u)
                physical = address & 0x1fffffffu;
            else if (address > kSize)
                return false;
            return physical <= kSize && size <= kSize - physical;
        }

        bool read(uint32_t address, void *dest, size_t size) const noexcept
        {
            if (!contains(address, size)) return false;
            if (size == 0) return true;
            std::memcpy(dest, m_bytes.data() + physicalAddress(address), size);
            return true;
        }

        bool write(uint32_t address, const void *src, size_t size) noexcept
        {
            if (!contains(address, size)) return false;
            if (size == 0) return true;
            std::memcpy(m_bytes.data() + physicalAddress(address), src, size);
            return true;
        }

        bool zero(uint32_t address, size_t size) noexcept
        {
            if (!contains(address, size)) return false;
            if (size) std::memset(m_bytes.data() + physicalAddress(address), 0, size);
            return true;
        }

    private:
        struct Block { uint32_t address = 0; uint32_t size = 0; };
        uint32_t physicalAddress(uint32_t address) const noexcept
        {
            return address >= 0x80000000u && address < 0xa0000000u
                       ? address & 0x1fffffffu : address;
        }
        size_t activeCount() const noexcept
        {
            size_t count = 0;
            for (const auto &entry : m_allocated) count += entry.size != 0;
            return count;
        }

        std::array<uint8_t, kSize> m_bytes{};
        std::array<Block, 512> m_free{};
        std::array<Block, 256> m_allocated{};
        size_t m_freeCount = 0;
    };
}
