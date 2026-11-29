#pragma once

#include <glm/glm.hpp>

namespace lm {

struct PushConstants {
	glm::mat4 model;
};
static_assert(sizeof(PushConstants) <= 128);

struct TonemapPushConstants {
	float exposure;
	uint32_t op; // 0 - None, 1 - ACES, 2 - Reinhard
};
static_assert(sizeof(TonemapPushConstants) <= 128);

} // namespace lm
