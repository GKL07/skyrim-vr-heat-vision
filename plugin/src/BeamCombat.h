#pragma once

#include <algorithm>
#include <cmath>
#include <optional>

namespace HeatVision::Combat
{
	struct Impact
	{
		RE::NiPoint3 point;
		RE::Actor* actor;
		RE::NiAVObject* object;
	};

	// Read the closest spell collision on the main thread. Never skip a wall
	// or look for an actor behind it, even when the wall has no owning ref.
	inline std::optional<Impact> Trace(RE::Actor& player, RE::bhkWorld& world,
		const RE::NiPoint3& origin, const RE::NiPoint3& direction, float range)
	{
		const float scale = RE::bhkWorld::GetWorldScale();
		RE::CFilter filter{};
		player.GetCollisionFilterInfo(filter);
		float start = 0.0f;
		for (int attempt = 0; attempt < 8 && start < range; ++attempt) {
			RE::bhkPickData pick{};
			auto& input = pick.rayInput;
			input.filterInfo.SetSystemGroup(filter.GetSystemGroup());
			input.filterInfo.SetCollisionLayer(RE::COL_LAYER::kSpell);
			input.enableShapeCollectionFilter = true;
			input.from = RE::hkVector4((origin + direction * start) * scale);
			input.to = RE::hkVector4((origin + direction * range) * scale);
			pick.ray = input.to - input.from;
			world.PickObject(pick);
			const auto& result = pick.rayOutput;
			const float fraction = result.hitFraction;
			if (!result.HasHit() || !std::isfinite(fraction) || fraction < 0.0f || fraction > 1.0f) {
				return std::nullopt;
			}

			const float distance = start + (range - start) * fraction;
			const auto point = origin + direction * distance;
			const auto& body = *result.rootCollidable;
			if (body.GetCollisionLayer() == RE::COL_LAYER::kWard) {
				return Impact{ point, nullptr, nullptr };
			}
			auto* ref = RE::TESHavokUtilities::FindCollidableRef(body);
			auto* object = RE::TESHavokUtilities::FindCollidableObject(body);
			if (!ref && object) {
				ref = object->GetUserData();
			}
			if (ref == &player) {
				// Some VR body mods add separate player colliders near the eyes.
				start = distance + 0.5f;
				continue;
			}
			return Impact{ point, ref ? ref->As<RE::Actor>() : nullptr, object };
		}
		return std::nullopt;
	}

	// Add only the missing component along the beam. Ten hits per second
	// must not accelerate the target indefinitely or erase lateral motion.
	inline void Push(RE::Actor& player, const Impact& impact, const RE::NiPoint3& direction,
		float force, bool stagger)
	{
		if (force <= 0.0f) {
			return;
		}
		auto& actor = *impact.actor;
		if (actor.IsDead() || actor.IsInRagdollState()) {
			auto* node = impact.object;
			auto* collision = node && node->collisionObject ? node->collisionObject->AsBhkNiCollisionObject() : nullptr;
			auto* body = collision && collision->body ? collision->body->AsBhkRigidBody() : nullptr;
			if (body) {
				body->SetLinearImpulse(RE::hkVector4(direction * std::min(force, 12.0f)));
			}
			return;
		}

		auto* controller = actor.GetCharController();
		if (!controller || controller->flags.any(RE::CHARACTER_FLAGS::kNotPushable,
				RE::CHARACTER_FLAGS::kNotPushablePermanent, RE::CHARACTER_FLAGS::kNoSim)) {
			return;
		}
		const RE::hkVector4 axis{ direction.x, direction.y, 0.0f, 0.0f };
		RE::hkVector4 velocity;
		controller->GetLinearVelocityImpl(velocity);
		const float speed = std::min(0.5f * force, 4.0f);
		const float added = std::clamp(speed - velocity.Dot3(axis), 0.0f, speed);
		if (added > 0.0f) {
			controller->SetLinearVelocityImpl(velocity + axis * RE::hkVector4(added));
		}
		if (stagger && !actor.IsStaggering()) {
			actor.Stagger(std::min(force * 0.1f, 1.0f), &player);
		}
	}
}
