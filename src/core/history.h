// The last minute or so of every graph. Filled from each sample whether or
// not the Performance tab exists yet, so it opens with a past.
#pragma once

#include "system.h"

#include <array>
#include <map>

namespace core {

class History {
public:
    static constexpr int Capacity = 60;

    void push(double value)
    {
        m_values[size_t((m_start + m_size) % Capacity)] = value;
        if (m_size < Capacity)
            ++m_size;
        else
            m_start = (m_start + 1) % Capacity;
    }
    int size() const { return m_size; }
    // 0 is the oldest value kept.
    double at(int i) const { return m_values[size_t((m_start + i) % Capacity)]; }
    double max() const
    {
        double most = 0;
        for (int i = 0; i < m_size; ++i)
            most = std::max(most, at(i));
        return most;
    }

private:
    std::array<double, Capacity> m_values{};
    int m_start = 0;
    int m_size = 0;
};

struct DiskHistory {
    History active, read, write;
};
struct NetHistory {
    History receive, send;
};

struct GpuHistory {
    History busy;
    std::map<QString, History> engines;
};
struct NpuHistory {
    History usage, memory;
};

struct PerfHistory {
    History cpu;
    std::vector<History> cores;
    History memory; // percent used
    std::map<QString, DiskHistory> disks;
    std::map<QString, NetHistory> nets;
    std::map<QString, GpuHistory> gpus; // by PCI address
    std::map<QString, NpuHistory> npus;
    std::map<QString, History> temps; // degrees Celsius, by sensor
    History hottest;
    Performance latest;

    // The past of a drive or an interface that is gone is dropped. Not by
    // push: graphs hold pointers into these maps, so whoever owns the
    // graphs calls this just before pointing them anew.
    void prune()
    {
        auto drop = [](auto& kept, const auto& present) {
            std::erase_if(kept, [&](const auto& item) {
                return std::none_of(present.begin(), present.end(), [&](const auto& p) { return p.name == item.first; });
            });
        };
        drop(disks, latest.disks);
        drop(nets, latest.nets);
    }

    // A value that could not be read leaves no point: the graph has a
    // shorter past, not a false zero.
    void push(const Performance& now)
    {
        latest = now;
        if (now.cpu.usage)
            cpu.push(*now.cpu.usage);
        if (!now.cpu.cores.empty()) {
            cores.resize(now.cpu.cores.size());
            for (size_t i = 0; i < cores.size(); ++i)
                cores[i].push(now.cpu.cores[i]);
        }
        if (const auto& m = now.memory.info; m && m->total)
            memory.push(100.0 * double(m->total - m->available) / double(m->total));
        for (const DiskState& disk : now.disks) {
            DiskHistory& h = disks[disk.name];
            if (disk.active)
                h.active.push(*disk.active);
            if (disk.read)
                h.read.push(*disk.read);
            if (disk.write)
                h.write.push(*disk.write);
        }
        // GPUs are read only while the Performance tab shows. A sample
        // without them says nothing about them, least of all that they left.
        for (const GpuState& gpu : now.gpus) {
            GpuHistory& h = gpus[gpu.name];
            if (gpu.busy)
                h.busy.push(*gpu.busy);
            for (const auto& [engine, percent] : gpu.engines)
                h.engines[engine].push(percent);
            // A driver lists an engine only for clients that used it. One
            // whose last client left is idle, not stopped in time.
            if (gpu.rates)
                for (auto& [engine, past] : h.engines)
                    if (std::none_of(gpu.engines.begin(), gpu.engines.end(), [&](const auto& e) { return e.first == engine; }))
                        past.push(0);
        }
        for (const NpuState& npu : now.npus) {
            NpuHistory& h = npus[npu.name];
            if (npu.usage)
                h.usage.push(*npu.usage);
            if (npu.memory)
                h.memory.push(double(*npu.memory));
        }
        double hot = 0;
        for (const TempState& temp : now.temps) {
            temps[temp.name].push(temp.celsius);
            hot = std::max(hot, temp.celsius);
        }
        if (!now.temps.empty())
            hottest.push(hot);
        for (const NetState& net : now.nets) {
            NetHistory& h = nets[net.name];
            if (net.receive)
                h.receive.push(*net.receive);
            if (net.send)
                h.send.push(*net.send);
        }
    }
};

} // namespace core
