#pragma once

#include "lumen_engine/core/window.hpp"
#include "lumen_engine/gfx/mesh.hpp"
#include "lumen_engine/gfx/primitives.hpp"
#include "lumen_engine/gfx/vulkan/vk_buffer.hpp"
#include "lumen_engine/gfx/vulkan/vk_context.hpp"
#include "lumen_engine/gfx/vulkan/vk_descriptors.hpp"
#include "lumen_engine/gfx/vulkan/vk_frame_data.hpp"
#include "lumen_engine/gfx/vulkan/vk_global_ubo.hpp"
#include "lumen_engine/gfx/vulkan/vk_gpu_profiler.hpp"
#include "lumen_engine/gfx/vulkan/vk_image.hpp"
#include "lumen_engine/gfx/vulkan/vk_pipeline.hpp"
#include "lumen_engine/gfx/vulkan/vk_pipeline_cache.hpp"
#include "lumen_engine/gfx/vulkan/vk_push_constants.hpp"
#include "lumen_engine/gfx/vulkan/vk_sampler.hpp"
#include "lumen_engine/gfx/vulkan/vk_swapchain.hpp"
#include "lumen_engine/gfx/vulkan/vk_uploader.hpp"
#include "lumen_engine/scene/camera.hpp"

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <optional>

namespace lm {

struct DrawItem {
	const Mesh *mesh;
	glm::mat4 model;
};

class Renderer {
	static constexpr uint32_t k_FramesInFlight{ 3 };
	static constexpr VkFormat k_DepthFormat{ VK_FORMAT_D32_SFLOAT };
	static constexpr VkFormat k_HdrFormat{ VK_FORMAT_R16G16B16A16_SFLOAT };

	struct FrameContext {
		VkCommandBuffer cmd{ VK_NULL_HANDLE };
		VkImage image{ VK_NULL_HANDLE };
		VkImageView imageView{ VK_NULL_HANDLE };
		VkExtent2D extent{ 0, 0 };
		uint32_t imageIndex{ 0 };
		uint32_t frameIndex{ 0 };
	};

public:
	struct TonemapSettings {
		float exposure{ 1.0f };
		uint32_t op{ 1 }; // 0 - None, 1 - ACES, 2 - Reinhard
	};

	TonemapSettings &GetTonemapSettings() { return m_Tonemap; }

	static constexpr VkClearColorValue k_GrayColor = { 0.1f, 0.1f, 0.1f, 1.0f };
	static constexpr VkClearColorValue k_DarkBlueColor = { 0.02f, 0.03f, 0.08f, 1.0f };
	static constexpr VkClearColorValue k_BlackColor = { 0.0f, 0.0f, 0.0f, 1.0f };

	void SetClearColor(VkClearColorValue color) { m_ClearColor = color; }
	VkClearColorValue GetClearColor() const { return m_ClearColor; }

public:
	Renderer(const Window &window);
	~Renderer();

	Mesh CreateMesh(const MeshData &data, std::string_view name = "Mesh");

	void BeginScene(const Camera &camera, float time, float dt);
	void Submit(const Mesh &mesh, const glm::mat4 &model);

	bool BeginFrame();
	void RenderScene();
	void EndFrame();

	void BeginUI();
	void EndUI();

	void OnResize();
	void WaitIdle() const;

	const GpuProfiler &GetProfiler() const { return m_Profiler; }
	uint32_t GetDrawCalls() const { return m_DrawCalls; }

private:
	void CreateFrames();
	void CreateDescriptors();
	void CreatePipelines();
	void CreateDepthImage();
	void InitImGui();
	void CreateTexture();
	void DestroyFrames();

	void CreateHdrImage();
	void UpdateTonemapSet();
	void TonemapPass();

private:
	const Window &m_Window;
	VulkanContext m_Context;

	GpuProfiler m_Profiler;
	uint32_t m_FrameZone{ UINT32_MAX };

	VulkanSwapchain m_Swapchain;
	VulkanImage m_DepthImage;

	VulkanImage m_HdrImage;
	TonemapSettings m_Tonemap{};
	std::optional<VulkanPipeline> m_TonemapPipeline;
	VkDescriptorSetLayout m_TonemapSetLayout{ VK_NULL_HANDLE };
	VkDescriptorSet m_TonemapSet{ VK_NULL_HANDLE };
	VkClearColorValue m_ClearColor{};

	bool m_NeedsResize{ false };

	VulkanPipelineCache m_PipelineCache;
	std::optional<VulkanPipeline> m_Pipeline;

	VulkanUploader m_Uploader;

	std::optional<DescriptorAllocator> m_DescriptorAllocator;
	VkDescriptorSetLayout m_GlobalSetLayout{ VK_NULL_HANDLE }; // set 0
	VkDescriptorSetLayout m_MaterialSetLayout{ VK_NULL_HANDLE }; // set 1
	std::array<VulkanBuffer, k_FramesInFlight> m_GlobalUBOs;
	std::array<VkDescriptorSet, k_FramesInFlight> m_GlobalSets{};
	GlobalUBO m_SceneData{};
	VkDescriptorSet m_TextureSet{ VK_NULL_HANDLE };

	VulkanImage m_Texture;
	std::optional<VulkanSampler> m_Sampler;

	VkDescriptorPool m_ImGuiPool{ VK_NULL_HANDLE };
	bool m_ImGuiReady{ false };

	std::array<FrameData, k_FramesInFlight> m_Frames{};
	uint32_t m_FrameIndex{ 0 };
	FrameContext m_FrameCtx{};
	bool m_FrameActive{ false };

	std::vector<DrawItem> m_DrawList;
	bool m_SceneRendered{ false };
	uint32_t m_DrawCalls{ 0 };
};

} // namespace lm
