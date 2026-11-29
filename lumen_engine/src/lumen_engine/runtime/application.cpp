#include "lumen_engine/runtime/application.hpp"

#include "lumen_engine/core/events/app_events.hpp"
#include "lumen_engine/core/events/event.hpp"
#include "lumen_engine/core/events/event_dispatcher.hpp"
#include "lumen_engine/core/events/keyboard_events.hpp"
#include "lumen_engine/core/events/mouse_events.hpp"

#include <GLFW/glfw3.h>

#include <cassert>
#include <stdexcept>

namespace lm {

Application::Application(const ApplicationCmdArgs &args) : m_Args{ args } {
	assert(!s_Instance && "Application already exists!");

	InitGlfwCallbacks(m_Window.handle);
	m_Renderer.emplace(m_Window);

	s_Instance = this;
}

Application::~Application() {
	m_LayerStack.Clear();
	m_Renderer->WaitIdle();
	s_Instance = nullptr;
}

Application &Application::Get() {
	assert(s_Instance != nullptr);
	return *s_Instance;
}

void Application::Run() {
	m_Running = true;
	m_LastTime = Clock::now();

	while (!glfwWindowShouldClose(m_Window.handle) && m_Running) {
		glfwPollEvents();
		Frame();
	}
}

void Application::Close() {
	m_Running = false;
}

void Application::OnEvent(Event &e) {
	EventDispatcher dp{ e };
	dp.Dispatch<WindowCloseEvent>([this](WindowCloseEvent &e) { return OnWindowClose(e); });
	dp.Dispatch<WindowResizeEvent>([this](WindowResizeEvent &e) { return OnWindowResize(e); });
	dp.Dispatch<AppTickEvent>([this](AppTickEvent &e) { return OnAppTick(e); });

	for (auto it = m_LayerStack.rbegin(); it != m_LayerStack.rend(); ++it) {
		if (e.handled) {
			break;
		}
		(*it)->OnEvent(e);
	}
}

void Application::Frame() {
	auto now = Clock::now();
	float ts = std::chrono::duration<float>(now - m_LastTime).count();
	m_LastTime = now;

	for (auto &layer : m_LayerStack) {
		layer->OnUpdate(ts);
	}

	if (m_Renderer->BeginFrame()) {
		for (auto &layer : m_LayerStack) {
			layer->OnRender();
		}

		m_Renderer->BeginUI();
		for (auto &layer : m_LayerStack) {
			layer->OnUIRender();
		}
		m_Renderer->EndUI();

		m_Renderer->EndFrame();
	}
}

void Application::InitGlfwCallbacks(GLFWwindow *handle) {
	glfwSetWindowUserPointer(handle, this);

	glfwSetWindowCloseCallback(handle, [](GLFWwindow *window) {
		auto *self = static_cast<Application *>(glfwGetWindowUserPointer(window));

		WindowCloseEvent e{};
		self->OnEvent(e);
	});

	glfwSetWindowRefreshCallback(handle, [](GLFWwindow *window) {
		auto *self = static_cast<Application *>(glfwGetWindowUserPointer(window));

		AppTickEvent e{};
		self->OnEvent(e);
	});

	glfwSetFramebufferSizeCallback(handle, [](GLFWwindow *window, int width, int height) {
		auto *self = static_cast<Application *>(glfwGetWindowUserPointer(window));

		WindowResizeEvent e{ static_cast<uint32_t>(width), static_cast<uint32_t>(height) };
		self->OnEvent(e);
	});

	glfwSetWindowFocusCallback(handle, [](GLFWwindow *window, int focused) {
		auto *self = static_cast<Application *>(glfwGetWindowUserPointer(window));

		if (focused) {
			WindowFocusEvent e{};
			self->OnEvent(e);
		} else {
			WindowLostFocusEvent e{};
			self->OnEvent(e);
		}
	});

	glfwSetWindowPosCallback(handle, [](GLFWwindow *window, int xpos, int ypos) {
		auto *self = static_cast<Application *>(glfwGetWindowUserPointer(window));

		WindowMovedEvent e{ xpos, ypos };
		self->OnEvent(e);
	});

	glfwSetKeyCallback(handle, [](GLFWwindow *window, int key, int scancode, int action, int mods) {
		auto *self = static_cast<Application *>(glfwGetWindowUserPointer(window));

		switch (action) {
			case GLFW_PRESS: {
				KeyPressedEvent e{ static_cast<KeyCode>(key), 0, static_cast<Modifiers>(mods) };
				self->OnEvent(e);
				break;
			}
			case GLFW_RELEASE: {
				KeyReleasedEvent e{ static_cast<KeyCode>(key), static_cast<Modifiers>(mods) };
				self->OnEvent(e);
				break;
			}
			case GLFW_REPEAT: {
				KeyPressedEvent e{ static_cast<KeyCode>(key), 1, static_cast<Modifiers>(mods) };
				self->OnEvent(e);
				break;
			}
		}
	});

	glfwSetCharCallback(handle, [](GLFWwindow *window, unsigned int codepoint) {
		auto *self = static_cast<Application *>(glfwGetWindowUserPointer(window));

		KeyTypedEvent e{ static_cast<char32_t>(codepoint) };
		self->OnEvent(e);
	});

	glfwSetCursorPosCallback(handle, [](GLFWwindow *window, double xpos, double ypos) {
		auto *self = static_cast<Application *>(glfwGetWindowUserPointer(window));

		MouseMovedEvent e{ static_cast<float>(xpos), static_cast<float>(ypos) };
		self->OnEvent(e);
	});

	glfwSetScrollCallback(handle, [](GLFWwindow *window, double xoffset, double yoffset) {
		auto *self = static_cast<Application *>(glfwGetWindowUserPointer(window));

		MouseScrolledEvent e{ static_cast<float>(xoffset), static_cast<float>(yoffset) };
		self->OnEvent(e);
	});

	glfwSetMouseButtonCallback(handle, [](GLFWwindow *window, int button, int action, int mods) {
		auto *self = static_cast<Application *>(glfwGetWindowUserPointer(window));

		switch (action) {
			case GLFW_PRESS: {
				MouseButtonPressedEvent e{ static_cast<MouseCode>(button) };
				self->OnEvent(e);
				break;
			}
			case GLFW_RELEASE: {
				MouseButtonReleasedEvent e{ static_cast<MouseCode>(button) };
				self->OnEvent(e);
				break;
			}
		}
	});
}

bool Application::OnWindowClose(WindowCloseEvent &) {
	Close();
	return false;
}

bool Application::OnWindowResize(WindowResizeEvent &) {
	m_Renderer->OnResize();
	return false;
}

bool Application::OnAppTick(AppTickEvent &) {
	Frame();
	return false;
}

} // namespace lm
