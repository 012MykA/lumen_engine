#pragma once

#include "lumen_engine/gfx/vulkan/vk_context.hpp"
#include "lumen_engine/gfx/vulkan/vk_debug.hpp"

#include <string>
#include <vector>

namespace lm {

class GpuProfiler final {
public:
	struct ZoneResult {
		std::string name;
		float ms;
	};

public:
	GpuProfiler(const VulkanContext &ctx, uint32_t framesInFlight, uint32_t maxZonesPerFrame = 32);
	~GpuProfiler();

	GpuProfiler(const GpuProfiler &) = delete;
	GpuProfiler &operator=(const GpuProfiler &) = delete;

	void BeginFrame(VkCommandBuffer cmd, uint32_t frameIndex);

	uint32_t BeginZone(VkCommandBuffer cmd, std::string_view name);
	void EndZone(VkCommandBuffer cmd, uint32_t zone);

	bool IsSupported() const { return m_Pool != VK_NULL_HANDLE; }

	const std::vector<ZoneResult> &GetResults() const { return m_Results; }

private:
	VkDevice m_Device{ VK_NULL_HANDLE };
	VkQueryPool m_Pool{ VK_NULL_HANDLE };
	uint32_t m_MaxZones;
	uint32_t m_Frame{ 0 };
	float m_PeriodNs{ 1.0f };
	uint64_t m_ValidMask{ ~0ull };

	std::vector<std::vector<std::string>> m_ZoneNames;
	std::vector<ZoneResult> m_Results;
};

class ScopedGpuZone final {
public:
	ScopedGpuZone(
			GpuProfiler &profiler,
			VkCommandBuffer cmd,
			const char *name,
			const debug::Color &c = debug::color::Pass);
	~ScopedGpuZone();

	ScopedGpuZone(const ScopedGpuZone &) = delete;
	ScopedGpuZone &operator=(const ScopedGpuZone &) = delete;

private:
	GpuProfiler &m_Profiler;
	VkCommandBuffer m_Cmd;
	debug::ScopedLabel m_Label;
	uint32_t m_Zone;
};

} // namespace lm
