#include "example_layer.hpp"

#include "platform.hpp"

#include <imgui.h>

#define APP (lm::Application::Get())
#define WINDOW (APP.GetWindow())

ExampleLayer::ExampleLayer() :
		Layer{ "ExampleLayer" },
		m_Renderer{ APP.GetRenderer() },
		m_Camera{ WINDOW },
		m_Cube{ m_Renderer.CreateMesh(lm::MakeCube(), "Cube") } {
	m_Camera.SetPosition({ 0.0f, 0.0f, 2.0f });
	if (IsSystemDarkTheme()) {
		SetWindowDarkMode(WINDOW.handle);
	}
}

ExampleLayer::~ExampleLayer() {
	m_Renderer.WaitIdle();
}

void ExampleLayer::OnEvent(lm::Event &event) {
	m_Camera.OnEvent(event);
}

void ExampleLayer::OnUpdate(float ts) {
	m_Camera.OnUpdate(ts);
	m_Time += ts;
	m_TimeStep = ts;
}

void ExampleLayer::OnRender() {
	m_Renderer.BeginScene(m_Camera, m_Time, m_TimeStep);
	int rows = 10, cols = 10;
	for (int i = 0; i < cols; i++) {
		for (int j = 0; j < rows; j++) {
			glm::mat4 model = glm::translate(glm::mat4{ 1.0f }, glm::vec3{ i * 2.0f, j * 2.0f, -4.0f });
			model = glm::rotate(model, m_Time * (0.5f + 0.25f * static_cast<float>(i)), glm::vec3{ 0.0f, 1.0f, 0.0f });
			m_Renderer.Submit(m_Cube, model);
		}
	}
	m_Renderer.Submit(m_Cube, glm::mat4{ 1.0f });

	m_Renderer.RenderScene();
}

void ExampleLayer::OnUIRender() {
	m_FpsSmooth = glm::mix(m_FpsSmooth, 1.0f / std::max(m_TimeStep, 1e-6f), 0.05f);

	ImGui::Begin("Stats", 0, ImGuiWindowFlags_AlwaysAutoResize);
	ImGui::Text("FPS: %.1f (%.2f ms)", m_FpsSmooth, 1000.0f / m_FpsSmooth);
	ImGui::Separator();
	ImGui::Text("GPU zones:");
	for (const auto &z : m_Renderer.GetProfiler().GetResults()) {
		ImGui::Text("  %-16s %.3f ms", z.name.c_str(), z.ms);
	}
	ImGui::Text("Draw calls: %u", m_Renderer.GetDrawCalls());

	auto &t = m_Renderer.GetTonemapSettings();
	ImGui::Separator();
	ImGui::DragFloat("Exposure", &t.exposure, 0.1f, 8.0f);

	const char *ops[] = { "None (clamp)", "ACES", "Reinhard" };
	int op = static_cast<int>(t.op);
	if (ImGui::Combo("Tonemap", &op, ops, 3)) {
		t.op = static_cast<uint32_t>(op);
	}

	VkClearColorValue clearColor = m_Renderer.GetClearColor();
	if (ImGui::DragFloat3("Clear Color", clearColor.float32, 0.01f, 0.0f, 1.0f)) {
		m_Renderer.SetClearColor(clearColor);
	}

	ImGui::End();
}
