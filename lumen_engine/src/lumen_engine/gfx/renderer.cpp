#include "lumen_engine/gfx/renderer.hpp"

#include "lumen_engine/gfx/vulkan/vk_shader_module.hpp"
#include "lumen_engine/gfx/vulkan/vk_utils.hpp"
#include "lumen_engine/gfx/vulkan/vk_vertex.hpp"

#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_vulkan.h>
#include <stb_image.h>

#include <format>

#define PIPELINE_CACHE_PATH "assets/cache/vk_pipeline_cache.bin"
#define FORWARD_SHADER_PATH "assets/shaders/bin/pretty_shader.slang.spv"
#define TONEMAP_SHADER_PATH "assets/shaders/bin/tonemap.slang.spv"
#define TEXTURE_PATH "assets/textures/texture4k.jpg"

namespace lm {

Renderer::Renderer(const Window &window) :
		m_Window{ window },
		m_Context{ m_Window },
		m_Profiler{ m_Context, k_FramesInFlight },
		m_Swapchain{ m_Context },
		m_PipelineCache{ m_Context.GetVkDevice(), PIPELINE_CACHE_PATH },
		m_Uploader{
			m_Context.GetVkDevice(),
			m_Context.GetGraphicsQueue(),
			m_Context.GetQueueFamilyIndices().graphicsFamily.value()
		} {
	CreateFrames();
	CreateTexture();
	CreateDescriptors();
	CreateDepthImage();
	CreateHdrImage();
	UpdateTonemapSet();
	CreatePipelines();
	InitImGui();
}

Renderer::~Renderer() {
	WaitIdle();

	ImGui_ImplVulkan_Shutdown();
	ImGui_ImplGlfw_Shutdown();
	ImGui::DestroyContext();

	DestroyFrames();

	VkDevice device = m_Context.GetVkDevice();
	vkDestroyDescriptorSetLayout(device, m_GlobalSetLayout, nullptr);
	vkDestroyDescriptorSetLayout(device, m_MaterialSetLayout, nullptr);
	vkDestroyDescriptorSetLayout(device, m_TonemapSetLayout, nullptr);
	vkDestroyDescriptorPool(device, m_ImGuiPool, nullptr);
}

Mesh Renderer::CreateMesh(const MeshData &data, std::string_view name) {
	Mesh mesh{ m_Uploader, m_Context.GetAllocator(), data.vertices, data.indices };

	m_Context.SetDebugName(mesh.GetVertexBuffer().GetVkBuffer(), std::format("{} VB", name));
	m_Context.SetDebugName(mesh.GetIndexBuffer().GetVkBuffer(), std::format("{} IB", name));

	return mesh;
}

void Renderer::BeginScene(const Camera &camera, float time, float dt) {
	m_SceneData = GlobalUBO{
		.view = camera.GetView(),
		.proj = camera.GetProjection(),
		.viewProj = camera.GetViewProjection(),
		.cameraPos = glm::vec4{ camera.GetPosition(), 1.0f },
		.time = { time, dt, 0.0f, 0.0f },
	};
	m_DrawList.clear();
}

void Renderer::Submit(const Mesh &mesh, const glm::mat4 &model) {
	assert(m_FrameActive);
	m_DrawList.emplace_back(&mesh, model);
}

bool Renderer::BeginFrame() {
	assert(!m_FrameActive && "Renderer::BeginFrame called twice");
	VkDevice device = m_Context.GetVkDevice();

	if (m_NeedsResize) {
		if (!m_Swapchain.Recreate()) {
			return false;
		}
		CreateDepthImage();
		CreateHdrImage();
		UpdateTonemapSet();
		m_NeedsResize = false;
	}

	FrameData &frame = m_Frames[m_FrameIndex];
	CHECK_VK(vkWaitForFences(device, 1, &frame.inFlight, VK_TRUE, UINT64_MAX));

	uint32_t imageIndex = 0;
	VkResult res = vkAcquireNextImageKHR(device, m_Swapchain.GetVkSwapchain(), UINT64_MAX,
			frame.imageAvailable, VK_NULL_HANDLE, &imageIndex);
	if (res == VK_ERROR_OUT_OF_DATE_KHR) {
		m_NeedsResize = true;
		return false;
	}
	if (res != VK_SUCCESS && res != VK_SUBOPTIMAL_KHR) {
		CHECK_VK(res);
	}
	CHECK_VK(vkResetFences(device, 1, &frame.inFlight));

	CHECK_VK(vkResetCommandPool(device, frame.pool, 0));
	VkCommandBufferBeginInfo begin{
		.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
		.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
	};
	CHECK_VK(vkBeginCommandBuffer(frame.cmd, &begin));

	m_Profiler.BeginFrame(frame.cmd, m_FrameIndex);
	m_FrameZone = m_Profiler.BeginZone(frame.cmd, "GPU Frame");

	m_FrameCtx = FrameContext{
		.cmd = frame.cmd,
		.image = m_Swapchain.GetImage(imageIndex),
		.imageView = m_Swapchain.GetImageView(imageIndex),
		.extent = m_Swapchain.GetExtent(),
		.imageIndex = imageIndex,
		.frameIndex = m_FrameIndex,
	};

	{
		ScopedGpuZone zone{ m_Profiler, m_FrameCtx.cmd, "Frame Setup", debug::color::Barrier };

		TransitionImage(m_FrameCtx.cmd, m_FrameCtx.image,
				/*oldLayout=*/VK_IMAGE_LAYOUT_UNDEFINED, /*newLayout=*/VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
				/*srcStage=*/VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, /*srcAccess=*/0,
				/*dstStage=*/VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, /*dstAccess=*/VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
				/*aspect=*/VK_IMAGE_ASPECT_COLOR_BIT);

		TransitionImage(m_FrameCtx.cmd, m_DepthImage.GetImage(),
				/*oldLayout=*/VK_IMAGE_LAYOUT_UNDEFINED, /*newLayout=*/VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
				/*srcStage=*/VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT, /*srcAccess=*/VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
				/*dstStage=*/VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT, /*dstAccess=*/VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT,
				/*aspect=*/VK_IMAGE_ASPECT_DEPTH_BIT);

		TransitionImage(m_FrameCtx.cmd, m_HdrImage.GetImage(),
				/*oldLayout=*/VK_IMAGE_LAYOUT_UNDEFINED, /*newLayout=*/VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
				/*srcStage=*/VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0 /*srcAccess=*/,
				/*dstStage=*/VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, /*dstAccess=*/VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
				/*aspect=*/VK_IMAGE_ASPECT_COLOR_BIT);
	}

	m_FrameActive = true;
	m_SceneRendered = false;
	m_DrawCalls = 0;

	return true;
}

void Renderer::RenderScene() {
	assert(m_FrameActive);
	VkCommandBuffer cmd = m_FrameCtx.cmd;

	ScopedGpuZone zone{ m_Profiler, cmd, "Forward Pass" };

	VkRenderingAttachmentInfo color{
		.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
		.imageView = m_HdrImage.GetImageView(),
		.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
		.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
		.storeOp = VK_ATTACHMENT_STORE_OP_STORE,
		.clearValue{ .color{ m_ClearColor } },
	};
	VkRenderingAttachmentInfo depth{
		.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
		.imageView = m_DepthImage.GetImageView(),
		.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
		.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
		.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
		.clearValue{ .depthStencil{ 1.0f, 0 } },
	};
	VkRenderingInfo rendering{
		.sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
		.renderArea{ { 0, 0 }, m_FrameCtx.extent },
		.layerCount = 1,
		.colorAttachmentCount = 1,
		.pColorAttachments = &color,
		.pDepthAttachment = &depth,
	};
	vkCmdBeginRendering(cmd, &rendering);
	{
		vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_Pipeline->GetVkPipeline());

		const VkExtent2D extent = m_Swapchain.GetExtent();
		VkViewport viewport{
			0.0f, 0.0f,
			static_cast<float>(extent.width), static_cast<float>(extent.height),
			0.0f, 1.0f
		};
		VkRect2D scissor{ { 0, 0 }, extent };
		vkCmdSetViewport(cmd, 0, 1, &viewport);
		vkCmdSetScissor(cmd, 0, 1, &scissor);

		m_GlobalUBOs[m_FrameCtx.frameIndex].Write(&m_SceneData, sizeof(GlobalUBO));
		vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
				m_Pipeline->GetVkPipelineLayout(), 0,
				1, &m_GlobalSets[m_FrameCtx.frameIndex],
				0, nullptr);

		for (const DrawItem &item : m_DrawList) {
			const PushConstants pc{ .model = item.model };
			vkCmdPushConstants(cmd, m_Pipeline->GetVkPipelineLayout(),
					VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(PushConstants), &pc);

			vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
					m_Pipeline->GetVkPipelineLayout(), 1,
					1, &m_TextureSet,
					0, nullptr);

			item.mesh->Draw(cmd);
			m_DrawCalls += 1;
		}
	}
	vkCmdEndRendering(cmd);

	m_SceneRendered = true;
}

void Renderer::EndFrame() {
	assert(m_FrameActive && "Renderer::EndFrame called without Renderer::BeginFrame");

	{
		ScopedGpuZone zone{ m_Profiler, m_FrameCtx.cmd, "Present Transition", debug::color::Barrier };

		TransitionImage(m_FrameCtx.cmd, m_FrameCtx.image,
				/*oldLayout=*/VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, /*newLayout=*/VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
				/*srcStage=*/VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, /*srcAccess=*/VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
				/*dstStage=*/VK_PIPELINE_STAGE_2_NONE, /*dstAccess=*/0,
				/*aspect=*/VK_IMAGE_ASPECT_COLOR_BIT);
	}
	m_Profiler.EndZone(m_FrameCtx.cmd, m_FrameZone);
	CHECK_VK(vkEndCommandBuffer(m_FrameCtx.cmd));

	FrameData &frame = m_Frames[m_FrameIndex];

	VkSemaphore renderFinished = m_Swapchain.GetRenderFinished(m_FrameCtx.imageIndex);
	VkSemaphoreSubmitInfo wait{
		.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
		.semaphore = frame.imageAvailable,
		.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
	};
	VkSemaphoreSubmitInfo signal{
		.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
		.semaphore = renderFinished,
		.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
	};
	VkCommandBufferSubmitInfo cmdInfo{
		.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
		.commandBuffer = frame.cmd,
	};
	VkSubmitInfo2 submit{
		.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
		.waitSemaphoreInfoCount = 1,
		.pWaitSemaphoreInfos = &wait,
		.commandBufferInfoCount = 1,
		.pCommandBufferInfos = &cmdInfo,
		.signalSemaphoreInfoCount = 1,
		.pSignalSemaphoreInfos = &signal,
	};
	CHECK_VK(vkQueueSubmit2(m_Context.GetGraphicsQueue(), 1, &submit, frame.inFlight));

	VkSwapchainKHR swapchain = m_Swapchain.GetVkSwapchain();
	VkPresentInfoKHR present{
		.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
		.waitSemaphoreCount = 1,
		.pWaitSemaphores = &renderFinished,
		.swapchainCount = 1,
		.pSwapchains = &swapchain,
		.pImageIndices = &m_FrameCtx.imageIndex,
	};
	VkResult res = vkQueuePresentKHR(m_Context.GetPresentQueue(), &present);
	if (res == VK_ERROR_OUT_OF_DATE_KHR || res == VK_SUBOPTIMAL_KHR) {
		m_NeedsResize = true;
	} else {
		CHECK_VK(res);
	}

	m_FrameIndex = (m_FrameIndex + 1) % k_FramesInFlight;
	m_FrameActive = false;
}

void Renderer::BeginUI() {
	assert(m_FrameActive);

	ImGui_ImplVulkan_NewFrame();
	ImGui_ImplGlfw_NewFrame();
	ImGui::NewFrame();
}

void Renderer::EndUI() {
	assert(m_FrameActive);

	ImGui::Render();

	TonemapPass();

	VkCommandBuffer cmd = m_FrameCtx.cmd;
	ScopedGpuZone zone{ m_Profiler, cmd, "UI Pass", debug::color::Ui };

	VkRenderingAttachmentInfo attachemnt{
		.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
		.imageView = m_FrameCtx.imageView,
		.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
		.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD,
		.storeOp = VK_ATTACHMENT_STORE_OP_STORE,
	};
	VkRenderingInfo renderingInfo{
		.sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
		.renderArea{ { 0, 0 }, m_FrameCtx.extent },
		.layerCount = 1,
		.colorAttachmentCount = 1,
		.pColorAttachments = &attachemnt,
	};
	vkCmdBeginRendering(cmd, &renderingInfo);
	ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), cmd);
	vkCmdEndRendering(cmd);
}

void Renderer::OnResize() {
	m_NeedsResize = true;
}

void Renderer::WaitIdle() const {
	m_Context.DeviceWaitIdle();
}

void Renderer::CreateFrames() {
	VkDevice device = m_Context.GetVkDevice();
	for (uint32_t i = 0; i < k_FramesInFlight; ++i) {
		FrameData &f = m_Frames[i];

		VkCommandPoolCreateInfo poolInfo{
			.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
			.queueFamilyIndex = m_Context.GetQueueFamilyIndices().graphicsFamily.value(),
		};
		CHECK_VK(vkCreateCommandPool(device, &poolInfo, nullptr, &f.pool));

		VkCommandBufferAllocateInfo allocInfo{
			.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
			.commandPool = f.pool,
			.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
			.commandBufferCount = 1,
		};
		CHECK_VK(vkAllocateCommandBuffers(device, &allocInfo, &f.cmd));

		VkFenceCreateInfo fenceInfo{
			.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,
			.flags = VK_FENCE_CREATE_SIGNALED_BIT,
		};
		CHECK_VK(vkCreateFence(device, &fenceInfo, nullptr, &f.inFlight));

		VkSemaphoreCreateInfo semInfo{ .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
		CHECK_VK(vkCreateSemaphore(device, &semInfo, nullptr, &f.imageAvailable));

		m_Context.SetDebugName(f.pool, std::format("Frame {} Pool", i));
		m_Context.SetDebugName(f.cmd, std::format("Frame {} Cmd", i));
		m_Context.SetDebugName(f.inFlight, std::format("Frame {} InFlight Fence", i));
		m_Context.SetDebugName(f.imageAvailable, std::format("Frame {} ImageAvailable", i));
	}
}

void Renderer::CreateDescriptors() {
	VkDevice device = m_Context.GetVkDevice();

	constexpr std::array ratios = {
		DescriptorAllocator::PoolRatio{ VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1.0f },
		DescriptorAllocator::PoolRatio{ VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1.0f },
	};
	m_DescriptorAllocator.emplace(device, 16u, ratios);

	m_GlobalSetLayout = DescriptorSetLayoutBuilder{}
								.AddBinding(0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
										VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT)
								.Build(device);

	m_MaterialSetLayout = DescriptorSetLayoutBuilder{}
								  .AddBinding(0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_SHADER_STAGE_FRAGMENT_BIT)
								  .Build(device);

	m_Context.SetDebugName(m_GlobalSetLayout, "Global Set Layout (set 0)");
	m_Context.SetDebugName(m_MaterialSetLayout, "Material Set Layout (set 1)");

	for (uint32_t i = 0; i < k_FramesInFlight; ++i) {
		m_GlobalUBOs[i] = VulkanBuffer::CreateMapped(m_Context.GetAllocator(),
				sizeof(GlobalUBO), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
		m_GlobalSets[i] = m_DescriptorAllocator->Allocate(m_GlobalSetLayout);

		DescriptorWriter{}
				.WriteBuffer(0, m_GlobalUBOs[i].GetVkBuffer(), sizeof(GlobalUBO), 0,
						VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER)
				.Update(device, m_GlobalSets[i]);

		m_Context.SetDebugName(m_GlobalUBOs[i].GetVkBuffer(), std::format("Global UBO {}", i));
		m_Context.SetDebugName(m_GlobalSets[i], std::format("Global Set {}", i));
	}

	m_TextureSet = m_DescriptorAllocator->Allocate(m_MaterialSetLayout);
	DescriptorWriter{}
			.WriteImage(0, m_Texture.GetImageView(), m_Sampler->GetVkSampler(),
					VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER)
			.Update(device, m_TextureSet);

	m_Context.SetDebugName(m_TextureSet, "Texture Set");

	// Tonemap
	m_TonemapSetLayout = DescriptorSetLayoutBuilder{}
								 .AddBinding(0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_SHADER_STAGE_FRAGMENT_BIT)
								 .Build(device);
	m_TonemapSet = m_DescriptorAllocator->Allocate(m_TonemapSetLayout);
	m_Context.SetDebugName(m_TonemapSetLayout, "Tonemap Set Layout");
	m_Context.SetDebugName(m_TonemapSet, "Tonemap Set");
}

void Renderer::CreatePipelines() {
	VkDevice device = m_Context.GetVkDevice();

	{ // Forward pass
		constexpr std::array bindings = { Vertex::GetBindingDescription() };
		constexpr std::array attributes = Vertex::GetAttributeDescriptions();

		const auto shaderCode = ReadSpirV(FORWARD_SHADER_PATH);
		VulkanShaderModule shader{ device, shaderCode };

		m_Pipeline = GraphicsPipelineBuilder{}
							 .SetShader(shader.GetVkShaderModule())
							 .SetVertexInput(bindings, attributes)
							 .SetCullMode(VK_CULL_MODE_BACK_BIT, VK_FRONT_FACE_COUNTER_CLOCKWISE)
							 .SetColorFormat(k_HdrFormat)
							 .SetDepthFormat(k_DepthFormat)
							 .AddDescriptorSetLayout(m_GlobalSetLayout) // set 0
							 .AddDescriptorSetLayout(m_MaterialSetLayout) // set 1
							 .SetPushConstants<PushConstants>(VK_SHADER_STAGE_VERTEX_BIT)
							 .Build(device, m_PipelineCache.GetVkPipelineCache());

		if (!m_Pipeline || m_Pipeline->GetVkPipeline() == VK_NULL_HANDLE) {
			throw std::runtime_error("Failed to create forward graphics pipeline");
		}

		m_Context.SetDebugName(m_Pipeline->GetVkPipeline(), "Forward Pipeline");
		m_Context.SetDebugName(m_Pipeline->GetVkPipelineLayout(), "Forward Pipeline Layout");
	}

	{ // Tonemap
		const auto shaderCode = ReadSpirV(TONEMAP_SHADER_PATH);
		VulkanShaderModule shader{ device, shaderCode };

		m_TonemapPipeline = GraphicsPipelineBuilder{}
									.SetShader(shader.GetVkShaderModule())
									.SetColorFormat(m_Swapchain.GetFormat())
									.AddDescriptorSetLayout(m_TonemapSetLayout)
									.SetPushConstants<TonemapPushConstants>(VK_SHADER_STAGE_FRAGMENT_BIT)
									.Build(device, m_PipelineCache.GetVkPipelineCache());

		if (!m_TonemapPipeline || m_TonemapPipeline->GetVkPipeline() == VK_NULL_HANDLE) {
			throw std::runtime_error("Failed to create tonemap graphics pipeline");
		}

		m_Context.SetDebugName(m_TonemapPipeline->GetVkPipeline(), "Tonemap Pipeline");
		m_Context.SetDebugName(m_TonemapPipeline->GetVkPipelineLayout(), "Tonemap Pipeline Layout");
	}
}

void Renderer::CreateDepthImage() {
	m_DepthImage = VulkanImage{
		m_Context.GetVkDevice(),
		m_Context.GetAllocator(),
		m_Swapchain.GetExtent(),
		k_DepthFormat,
		VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
		VK_IMAGE_ASPECT_DEPTH_BIT,
	};

	m_Context.SetDebugName(m_DepthImage.GetImage(), "Depth Image");
	m_Context.SetDebugName(m_DepthImage.GetImageView(), "Depth View");
}

void Renderer::InitImGui() {
	VkDescriptorPoolSize sizes[] = {
		{ VK_DESCRIPTOR_TYPE_SAMPLER, IMGUI_IMPL_VULKAN_MINIMUM_SAMPLER_POOL_SIZE },
		{ VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, IMGUI_IMPL_VULKAN_MINIMUM_SAMPLED_IMAGE_POOL_SIZE },
		{ VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 64 },
	};
	VkDescriptorPoolCreateInfo poolInfo{
		.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
		.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT,
		.maxSets = 64,
		.poolSizeCount = std::size(sizes),
		.pPoolSizes = sizes,
	};
	CHECK_VK(vkCreateDescriptorPool(m_Context.GetVkDevice(), &poolInfo, nullptr, &m_ImGuiPool));

	IMGUI_CHECKVERSION();
	ImGui::CreateContext();
	ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
	ImGui::StyleColorsDark();

	ImGui_ImplGlfw_InitForVulkan(m_Window.handle, true);

	VkFormat colorFormat = m_Swapchain.GetFormat();
	ImGui_ImplVulkan_InitInfo initInfo{
		.ApiVersion = VulkanContext::k_VulkanApiVersion,
		.Instance = m_Context.GetVkInstance(),
		.PhysicalDevice = m_Context.GetVkPhysicalDevice(),
		.Device = m_Context.GetVkDevice(),
		.QueueFamily = m_Context.GetQueueFamilyIndices().graphicsFamily.value(),
		.Queue = m_Context.GetGraphicsQueue(),
		.DescriptorPool = m_ImGuiPool,
		.MinImageCount = m_Swapchain.GetMinImageCount(),
		.ImageCount = m_Swapchain.GetImageCount(),
		.PipelineInfoMain{
				.MSAASamples = VK_SAMPLE_COUNT_1_BIT,
				.PipelineRenderingCreateInfo{
						.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
						.colorAttachmentCount = 1,
						.pColorAttachmentFormats = &colorFormat,
				},
		},
		.UseDynamicRendering = true,
	};

	if (!ImGui_ImplVulkan_Init(&initInfo)) {
		throw std::runtime_error("ImGui_ImplVulkan_Init failed");
	}

	m_ImGuiReady = true;
}

void Renderer::CreateTexture() {
	int texWidth, texHeight, texChannels;
	stbi_uc *pixels = stbi_load(TEXTURE_PATH, &texWidth, &texHeight, &texChannels, STBI_rgb_alpha);
	if (!pixels) {
		throw std::runtime_error{ std::format("failed to load texture: {}", TEXTURE_PATH) };
	}
	m_Texture = m_Uploader.UploadImage(pixels, texWidth, texHeight,
			VK_FORMAT_R8G8B8A8_SRGB, m_Context.GetAllocator());

	stbi_image_free(pixels);

	VkPhysicalDeviceProperties props;
	vkGetPhysicalDeviceProperties(m_Context.GetVkPhysicalDevice(), &props);
	m_Sampler.emplace(m_Context.GetVkDevice(), props.limits.maxSamplerAnisotropy);

	m_Context.SetDebugName(m_Texture.GetImage(), "Texture " TEXTURE_PATH);
	m_Context.SetDebugName(m_Texture.GetImageView(), "Texture View");
	m_Context.SetDebugName(m_Sampler->GetVkSampler(), "Default Sampler");
}

void Renderer::DestroyFrames() {
	VkDevice device = m_Context.GetVkDevice();
	for (auto &f : m_Frames) {
		vkDestroySemaphore(device, f.imageAvailable, nullptr);
		vkDestroyFence(device, f.inFlight, nullptr);
		vkDestroyCommandPool(device, f.pool, nullptr);
	}
}

void Renderer::CreateHdrImage() {
	m_HdrImage = VulkanImage{
		m_Context.GetVkDevice(), m_Context.GetAllocator(),
		m_Swapchain.GetExtent(), k_HdrFormat,
		VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
		VK_IMAGE_ASPECT_COLOR_BIT
	};
	m_Context.SetDebugName(m_HdrImage.GetImage(), "HDR Color Image");
	m_Context.SetDebugName(m_HdrImage.GetImageView(), "HDR Color View");
}

void Renderer::UpdateTonemapSet() {
	DescriptorWriter{}
			.WriteImage(0, m_HdrImage.GetImageView(), m_Sampler->GetVkSampler(),
					VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER)
			.Update(m_Context.GetVkDevice(), m_TonemapSet);
}

void Renderer::TonemapPass() {
	assert(m_SceneRendered);
	VkCommandBuffer cmd = m_FrameCtx.cmd;
	ScopedGpuZone zone{ m_Profiler, cmd, "Tonemap Pass" };

	TransitionImage(cmd, m_HdrImage.GetImage(),
			/*oldLayout=*/VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, /*newLayout=*/VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
			/*srcStage=*/VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, /*srcAccess=*/VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
			/*dstStage=*/VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, /*dstAccess=*/VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
			/*aspect=*/VK_IMAGE_ASPECT_COLOR_BIT);

	VkRenderingAttachmentInfo color{
		.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
		.imageView = m_FrameCtx.imageView,
		.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
		.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
		.storeOp = VK_ATTACHMENT_STORE_OP_STORE,
	};
	VkRenderingInfo info{
		.sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
		.renderArea = { { 0, 0 }, m_FrameCtx.extent },
		.layerCount = 1,
		.colorAttachmentCount = 1,
		.pColorAttachments = &color,
	};
	vkCmdBeginRendering(cmd, &info);
	{
		vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_TonemapPipeline->GetVkPipeline());

		VkViewport viewport{
			0.0f, 0.0f,
			static_cast<float>(m_FrameCtx.extent.width), static_cast<float>(m_FrameCtx.extent.height),
			0.0f, 1.0f
		};
		VkRect2D scissor{ { 0, 0 }, m_FrameCtx.extent };
		vkCmdSetViewport(cmd, 0, 1, &viewport);
		vkCmdSetScissor(cmd, 0, 1, &scissor);

		vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
				m_TonemapPipeline->GetVkPipelineLayout(), 0,
				1, &m_TonemapSet,
				0, nullptr);

		const TonemapPushConstants pc{ m_Tonemap.exposure, m_Tonemap.op };
		vkCmdPushConstants(cmd, m_TonemapPipeline->GetVkPipelineLayout(),
				VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);

		vkCmdDraw(cmd, 3, 1, 0, 0);
	}
	vkCmdEndRendering(cmd);
}

} // namespace lm
