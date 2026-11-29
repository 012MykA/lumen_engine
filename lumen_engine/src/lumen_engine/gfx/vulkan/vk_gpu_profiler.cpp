#include "lumen_engine/gfx/vulkan/vk_gpu_profiler.hpp"

#include "lumen_engine/core/log.hpp"

namespace lm {

GpuProfiler::GpuProfiler(
		const VulkanContext &ctx,
		uint32_t framesInFlight,
		uint32_t maxZonesPerFrame) :
		m_Device{ ctx.GetVkDevice() },
		m_MaxZones{ maxZonesPerFrame },
		m_ZoneNames(framesInFlight) {
	VkPhysicalDevice phys = ctx.GetVkPhysicalDevice();

	VkPhysicalDeviceProperties props;
	vkGetPhysicalDeviceProperties(phys, &props);
	m_PeriodNs = props.limits.timestampPeriod;

	uint32_t count = 0;
	vkGetPhysicalDeviceQueueFamilyProperties(phys, &count, nullptr);
	std::vector<VkQueueFamilyProperties> families(count);
	vkGetPhysicalDeviceQueueFamilyProperties(phys, &count, families.data());

	const uint32_t family = ctx.GetQueueFamilyIndices().graphicsFamily.value();
	const uint32_t validBits = families[family].timestampValidBits;
	if (validBits == 0 || m_PeriodNs == 0.0f) {
		LUMEN_CORE_WARN("GPU timestamps are not supported on the graphics queue");
		return;
	}

	m_ValidMask = validBits >= 64 ? ~0ull : ((1ull << validBits) - 1);

	VkQueryPoolCreateInfo info{
		.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
		.queryType = VK_QUERY_TYPE_TIMESTAMP,
		.queryCount = framesInFlight * m_MaxZones * 2,
	};
	CHECK_VK(vkCreateQueryPool(m_Device, &info, nullptr, &m_Pool));
}

GpuProfiler::~GpuProfiler() {
	if (m_Pool != VK_NULL_HANDLE) {
		vkDestroyQueryPool(m_Device, m_Pool, nullptr);
	}
}

void GpuProfiler::BeginFrame(VkCommandBuffer cmd, uint32_t frameIndex) {
	if (!IsSupported()) {
		return;
	}
	m_Frame = frameIndex;
	const uint32_t base = frameIndex * m_MaxZones * 2;
	auto &names = m_ZoneNames[frameIndex];

	if (!names.empty()) {
		const uint32_t queries = static_cast<uint32_t>(names.size()) * 2;
		std::vector<uint64_t> data(queries);
		const VkResult res = vkGetQueryPoolResults(m_Device, m_Pool, base, queries,
				data.size() * sizeof(uint64_t), data.data(), sizeof(uint64_t), VK_QUERY_RESULT_64_BIT);

		if (res == VK_SUCCESS) {
			m_Results.clear();
			for (size_t i = 0; i < names.size(); ++i) {
				const uint64_t t0 = data[i * 2] & m_ValidMask;
				const uint64_t t1 = data[i * 2 + 1] & m_ValidMask;
				const uint64_t delta = (t1 - t0) & m_ValidMask;
				m_Results.push_back({ names[i], static_cast<float>(delta * m_PeriodNs * 1e-6) });
			}
		}
		names.clear();
	}

	vkCmdResetQueryPool(cmd, m_Pool, base, m_MaxZones * 2);
}

uint32_t GpuProfiler::BeginZone(VkCommandBuffer cmd, std::string_view name) {
	if (!IsSupported()) {
		return UINT32_MAX;
	}
	auto &names = m_ZoneNames[m_Frame];
	if (names.size() >= m_MaxZones) {
		return UINT32_MAX;
	}
	const uint32_t zone = static_cast<uint32_t>(names.size());
	names.emplace_back(name);
	vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, m_Pool,
			m_Frame * m_MaxZones * 2 + zone * 2);

	return zone;
}

void GpuProfiler::EndZone(VkCommandBuffer cmd, uint32_t zone) {
	if (zone == UINT32_MAX) {
		return;
	}
	vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, m_Pool,
			m_Frame * m_MaxZones * 2 + zone * 2 + 1);
}

ScopedGpuZone::ScopedGpuZone(
		GpuProfiler &profiler,
		VkCommandBuffer cmd,
		const char *name,
		const debug::Color &c) : m_Profiler{ profiler },
								 m_Cmd{ cmd },
								 m_Label{ cmd, name, c },
								 m_Zone{ profiler.BeginZone(cmd, name) } {}

ScopedGpuZone::~ScopedGpuZone() {
	m_Profiler.EndZone(m_Cmd, m_Zone);
}

} // namespace lm
