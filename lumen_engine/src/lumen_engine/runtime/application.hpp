#pragma once

#include "lumen_engine/core/events/app_events.hpp"
#include "lumen_engine/core/events/window_events.hpp"
#include "lumen_engine/core/layer.hpp"
#include "lumen_engine/core/layer_stack.hpp"
#include "lumen_engine/core/window.hpp"
#include "lumen_engine/gfx/renderer.hpp"
#include "lumen_engine/runtime/app_cmd_args.hpp"

#include <chrono>
#include <optional>

namespace lm {

class Application {
	using Clock = std::chrono::high_resolution_clock;

public:
	explicit Application(const ApplicationCmdArgs &args);
	~Application();

	Application(const Application &) = delete;
	Application &operator=(const Application &) = delete;

	static Application &Get();

public:
	void Run();
	void Close();

	template <typename T>
		requires std::derived_from<T, Layer>
	void PushLayer(std::shared_ptr<T> layer) {
		m_LayerStack.PushLayer(std::move(layer));
	}

	template <typename T, typename... Args>
		requires std::derived_from<T, Layer>
	void PushLayer(Args &&...args) {
		m_LayerStack.PushLayer<T>(std::forward<Args>(args)...);
	}

	template <typename T>
		requires std::derived_from<T, Layer>
	void PushOverlay(std::shared_ptr<T> overlay) {
		m_LayerStack.PushOverlay(std::move(overlay));
	}

	template <typename T, typename... Args>
		requires std::derived_from<T, Layer>
	void PushOverlay(Args &&...args) {
		m_LayerStack.PushOverlay<T>(std::forward<Args>(args)...);
	}

public:
	const ApplicationCmdArgs &GetArgs() const { return m_Args; }
	const Window &GetWindow() const { return m_Window; }
	Renderer &GetRenderer() { return *m_Renderer; }

private:
	void OnEvent(Event &e);
	void Frame();

	void InitGlfwCallbacks(GLFWwindow *handle);

	bool OnWindowClose(WindowCloseEvent &);
	bool OnWindowResize(WindowResizeEvent &);
	bool OnAppTick(AppTickEvent &);

private:
	ApplicationCmdArgs m_Args;
	bool m_Running{ true };

	GlfwContext m_GlfwContext;
	Window m_Window;
	std::optional<Renderer> m_Renderer;
	LayerStack m_LayerStack;

	Clock::time_point m_LastTime;

private:
	inline static Application *s_Instance{ nullptr };
};

std::unique_ptr<Application> CreateApplication(const ApplicationCmdArgs &args);

} // namespace lm
