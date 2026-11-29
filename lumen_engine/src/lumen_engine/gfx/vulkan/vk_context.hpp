#pragma once

#include "lumen_engine/gfx/vulkan/vk_common.hpp"
#include "lumen_engine/gfx/vulkan/vk_debug.hpp"
#include "lumen_engine/gfx/vulkan/vk_queue_family_indices.hpp"

#include <span>

namespace lm {

struct Window;

class VulkanContext final {
public:
	static constexpr uint32_t k_VulkanApiVersion = VK_API_VERSION_1_3;

public:
	explicit VulkanContext(const Window &window);
	~VulkanContext();

	VulkanContext(const VulkanContext &) = delete;
	VulkanContext &operator=(const VulkanContext &) = delete;

	const lm::Window &GetWindow() const { return m_Window; }
	VkInstance GetVkInstance() const { return m_Instance; }
	VkSurfaceKHR GetVkSurface() const { return m_Surface; }
	VkPhysicalDevice GetVkPhysicalDevice() const { return m_PhysicalDevice; }
	const QueueFamilyIndices &GetQueueFamilyIndices() const { return m_QueueFamilyIndices; }
	VkDevice GetVkDevice() const { return m_Device; }
	VkQueue GetGraphicsQueue() const { return m_GraphicsQueue; }
	VkQueue GetPresentQueue() const { return m_PresentQueue; }
	VkQueue GetComputeQueue() const { return m_ComputeQueue; }
	VmaAllocator GetAllocator() const { return m_Allocator; }

	void DeviceWaitIdle() const;

	template <typename T>
	void SetDebugName(T handle, std::string_view name) const {
		debug::SetObjectName(m_Device, handle, name);
	}

private:
	void CreateInstance();
	void SetupDebugMessenger();
	void CreateSurface();
	void PickPhysicalDevice();
	void CreateDevice();
	void CreateAllocator();

private:
	void CheckExtensionsSupport(std::span<const char *> extensions) const;
	void CheckLayersSupport(std::span<const char *> layers) const;

	bool IsDeviceSuitable(VkPhysicalDevice device) const;

private:
	const lm::Window &m_Window;

	VkInstance m_Instance{ VK_NULL_HANDLE };
	VkDebugUtilsMessengerEXT m_DebugMessenger{ VK_NULL_HANDLE };
	VkSurfaceKHR m_Surface{ VK_NULL_HANDLE };

	VkPhysicalDevice m_PhysicalDevice{ VK_NULL_HANDLE };
	QueueFamilyIndices m_QueueFamilyIndices{};
	VkDevice m_Device{ VK_NULL_HANDLE };

	VkQueue m_GraphicsQueue{ VK_NULL_HANDLE };
	VkQueue m_PresentQueue{ VK_NULL_HANDLE };
	VkQueue m_ComputeQueue{ VK_NULL_HANDLE };

	VmaAllocator m_Allocator{ VK_NULL_HANDLE };
};

} // namespace lm
