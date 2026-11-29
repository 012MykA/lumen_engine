#pragma once

#include "lumen_engine/core/events/event.hpp"

namespace lm {

class AppTickEvent final : public Event {
public:
	AppTickEvent() = default;

	EVENT_CLASS_TYPE(AppTick)
	EVENT_CLASS_CATEGORY(EventCategory::Application)

private:
};

} // namespace lm
