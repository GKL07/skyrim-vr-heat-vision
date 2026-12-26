// Generates a Skyrim SE/VR (BSVersion 100) dual-eye beam mesh.
//
// Hierarchy:
//   HeatVisionBeam.nif: HeatVisionVisuals contains both rigid ribbons.
//   HeatVisionProjectile.nif: BeamEnd is the only child and marks the engine target.

#include <NifFile.hpp>
#include <Shaders.hpp>

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace
{
	constexpr float kPi = 3.14159265358979323846f;
	constexpr float kRibbonLength = 1024.0f;

	void CreateModel(nifly::NifFile& nif, const char* name)
	{
		nif.Create(nifly::NiVersion::getSSE());
		auto root = std::make_unique<nifly::BSFadeNode>();
		root->name.get() = name;
		root->flags = 14;
		nif.GetHeader().ReplaceBlock(0, std::move(root));
	}

	// Build a 3-plane crossed ribbon (star cross-section at 0, 60, 120 deg around +Y)
	// extending from y = 0 to y = kRibbonLength.
	// Using crossed ribbons guarantees smooth radial alpha falloff from every VR view angle.
	void BuildCrossedRibbon(
		float halfWidth,
		float vRepeat,
		std::vector<nifly::Vector3>& outVerts,
		std::vector<nifly::Triangle>& outTris,
		std::vector<nifly::Vector2>& outUVs,
		std::vector<nifly::Vector3>& outNormals)
	{
		outVerts.clear();
		outTris.clear();
		outUVs.clear();
		outNormals.clear();

		constexpr int kPlanes = 3;
		for (int p = 0; p < kPlanes; ++p) {
			const float angle = (kPi / static_cast<float>(kPlanes)) * static_cast<float>(p);
			const float cx = std::cos(angle);
			const float cz = std::sin(angle);
			const float nx = -cz;
			const float nz = cx;

			const uint16_t base = static_cast<uint16_t>(outVerts.size());

			// Start edge (y = 0)
			outVerts.emplace_back(-cx * halfWidth, 0.0f, -cz * halfWidth);
			outUVs.emplace_back(0.0f, 0.0f);
			outNormals.emplace_back(nx, 0.0f, nz);

			outVerts.emplace_back(cx * halfWidth, 0.0f, cz * halfWidth);
			outUVs.emplace_back(1.0f, 0.0f);
			outNormals.emplace_back(nx, 0.0f, nz);

			// End edge (y = kRibbonLength)
			outVerts.emplace_back(-cx * halfWidth, kRibbonLength, -cz * halfWidth);
			outUVs.emplace_back(0.0f, vRepeat);
			outNormals.emplace_back(nx, 0.0f, nz);

			outVerts.emplace_back(cx * halfWidth, kRibbonLength, cz * halfWidth);
			outUVs.emplace_back(1.0f, vRepeat);
			outNormals.emplace_back(nx, 0.0f, nz);

			outTris.emplace_back(base + 0, base + 1, base + 2);
			outTris.emplace_back(base + 1, base + 3, base + 2);
		}
	}

	void AddBeamLayer(
		nifly::NifFile& nif,
		nifly::NiNode* pivot,
		const std::string& shapeName,
		float halfWidth,
		float vRepeat,
		const nifly::Color4& baseColor,
		float baseColorScale,
		bool mist = false)
	{
		std::vector<nifly::Vector3> verts;
		std::vector<nifly::Triangle> tris;
		std::vector<nifly::Vector2> uvs;
		std::vector<nifly::Vector3> normals;
		BuildCrossedRibbon(halfWidth, vRepeat, verts, tris, uvs, normals);

		if (mist) {
			// Narrow at the headset, opening into a veil along the beam.
			for (auto& vertex : verts) {
				if (vertex.y == 0.0f) {
					vertex.x *= 0.16f;
					vertex.z *= 0.16f;
				}
			}
		}
		auto* shape = nif.CreateShapeFromData(shapeName, &verts, &tris, &uvs, &normals);
		if (!shape) {
			throw std::runtime_error("Failed to create shape: " + shapeName);
		}
		nif.SetParentNode(shape, pivot);
		nif.DeleteShader(shape);

		auto shader = std::make_unique<nifly::BSEffectShaderProperty>();
		shader->name.get() = shapeName + "_Shader";
		shader->shaderFlags1 = nifly::SLSF1_ZBUFFER_TEST;
		shader->shaderFlags2 = nifly::SLSF2_DOUBLE_SIDED;
		shader->sourceTexture.get() = mist ? R"(textures\magic\heatvisionvr\heatvisionmist.dds)" : R"(textures\magic\heatvisionvr\heatvisionbeam.dds)";
		shader->textureClampMode = 1;  // Clamp across the ribbon and tile along it.
		shader->falloffStartAngle = 1.0f;
		shader->falloffStopAngle = 1.0f;
		shader->falloffStartOpacity = 1.0f;
		shader->falloffStopOpacity = 1.0f;
		shader->baseColor = baseColor;
		shader->baseColorScale = baseColorScale;
		shape->ShaderPropertyRef()->index = nif.GetHeader().AddBlock(std::move(shader));

		constexpr uint16_t kBlendEnable = 1;
		constexpr uint16_t kSourceAlpha = 6 << 1;
		constexpr uint16_t kDestinationOne = 0 << 5;
		auto alpha = std::make_unique<nifly::NiAlphaProperty>();
		alpha->flags = kBlendEnable | kSourceAlpha | kDestinationOne;
		alpha->threshold = 0;
		nif.AssignAlphaProperty(shape, std::move(alpha));

		// Keep the rigid model in the frustum when the DLL stretches the ribbon.
		shape->SetBounds(nifly::BoundingSphere(nifly::Vector3{}, 4096.0f));
	}

}

int main(int argc, char** argv)
{
	const fs::path outPath = (argc > 1)
		? fs::path(argv[1])
		: fs::path("dist/Meshes/Magic/HeatVisionVR/HeatVisionBeam.nif");
	const auto projectilePath = outPath.parent_path() / "HeatVisionProjectile.nif";

	try {
		if (outPath.filename() == projectilePath.filename()) {
			throw std::runtime_error("Choose a different filename for the visual mesh");
		}
		nifly::NifFile nif;
		nif.Create(nifly::NiVersion::getSSE());
		nif.GetRootNode()->name.get() = "HeatVisionBeam";
		auto* rootNode = nif.GetRootNode();

		nifly::MatTransform endXform;
		endXform.Clear();
		endXform.translation = nifly::Vector3(0.0f, kRibbonLength, 0.0f);

		nifly::MatTransform identity;
		identity.Clear();
		auto* visualRoot = nif.AddNode("HeatVisionVisuals", identity, rootNode);
		visualRoot->flags |= 1u;  // App culled until the DLL positions the beams.

		// Classic Superman crimson heat vision: white-hot core + blazing crimson outer halo
		const nifly::Color4 coreColor(1.0f, 0.35f, 0.25f, 1.0f);
		const nifly::Color4 glowColor(1.0f, 0.03f, 0.01f, 0.70f);

		for (const std::string side : { "Left", "Right" }) {
			auto* pivot = nif.AddNode(side + "Beam", identity, visualRoot);
			AddBeamLayer(nif, pivot, side + "BeamCore", 0.95f, 8.0f, coreColor, 3.8f);
			AddBeamLayer(nif, pivot, side + "BeamGlow", 2.80f, 4.0f, glowColor, 2.4f);
			AddBeamLayer(nif, pivot, side + "BeamMist", 12.0f, 5.0f,
				nifly::Color4(1.0f, 0.095f, 0.055f, 0.22f), 1.4f, true);
		}

		if (outPath.has_parent_path()) {
			fs::create_directories(outPath.parent_path());
		}
		if (nif.Save(outPath) != 0) {
			std::cerr << "[ERR] Failed to save NIF to " << outPath << "\n";
			return 1;
		}

		// Round-trip verification: reload saved NIF with nifly and assert structure
		nifly::NifFile verify;
		if (verify.Load(outPath) != 0) {
			std::cerr << "[ERR] Round-trip verification failed to reload " << outPath << "\n";
			return 1;
		}

		const auto shapes = verify.GetShapeNames();
		if (shapes.size() != 6) {
			std::cerr << "[ERR] Expected 6 beam shapes, found " << shapes.size() << "\n";
			return 1;
		}
		auto* visualGroup = verify.FindBlockByName<nifly::NiNode>("HeatVisionVisuals");
		if (!visualGroup || verify.GetParentNode(visualGroup) != verify.GetRootNode() ||
			!(visualGroup->flags & 1u) || verify.FindBlockByName<nifly::NiNode>("BeamEnd")) {
			throw std::runtime_error("Invalid camera beam hierarchy");
		}

		for (const std::string side : { "Left", "Right" }) {
			auto* pivot = verify.FindBlockByName<nifly::NiNode>(side + "Beam");
			if (!pivot || verify.GetParentNode(pivot) != visualGroup) {
				throw std::runtime_error("Missing " + side + " beam pivot");
			}

			for (const char* layer : { "Core", "Glow", "Mist" }) {
				const auto name = side + "Beam" + layer;
				auto* shape = verify.FindBlockByName<nifly::BSTriShape>(name);
				if (!shape || verify.GetParentNode(shape) != pivot || !shape->SkinInstanceRef()->IsEmpty() ||
					shape->vertData.size() != 12) {
					throw std::runtime_error("Invalid rigid ribbon " + name);
				}
				const auto* alpha = verify.GetHeader().GetBlock(shape->AlphaPropertyRef());
				if (!alpha || alpha->flags != (1 | (6 << 1))) {
					throw std::runtime_error("Invalid additive blending on " + name);
				}

				std::size_t startVertices = 0;
				std::size_t endVertices = 0;
				for (const auto& vertex : shape->vertData) {
					startVertices += vertex.vert.y == 0.0f;
					endVertices += vertex.vert.y == kRibbonLength;
				}
				if (startVertices != 6 || endVertices != 6) {
					throw std::runtime_error("Invalid ribbon geometry for " + name);
				}
			}
		}

		std::cout << "[OK] Generated and round-trip verified " << outPath
		          << " (" << fs::file_size(outPath) << " bytes, SSE BSVersion "
		          << verify.GetHeader().GetVersion().Stream() << ", "
		          << shapes.size() << " rigid beam shapes)\n";

		nifly::NifFile projectile;
		CreateModel(projectile, "HeatVisionProjectile");
		projectile.AddNode("BeamEnd", endXform, projectile.GetRootNode());
		nifly::NifFile verifyProjectile;
		if (projectile.Save(projectilePath) != 0 || verifyProjectile.Load(projectilePath) != 0) {
			throw std::runtime_error("Could not save and reload the engine projectile mesh");
		}
		auto* engineEnd = verifyProjectile.FindBlockByName<nifly::NiNode>("BeamEnd");
		if (!engineEnd || verifyProjectile.GetParentNode(engineEnd) != verifyProjectile.GetRootNode() ||
			engineEnd->GetTransformToParent().translation != endXform.translation ||
			!verifyProjectile.GetShapeNames().empty()) {
			throw std::runtime_error("Engine projectile must have a BeamEnd marker and no visible geometry");
		}
		std::cout << "[OK] Generated and verified " << projectilePath << " (BeamEnd only)\n";
		return 0;
	} catch (const std::exception& ex) {
		std::cerr << "[ERR] Exception: " << ex.what() << "\n";
		return 1;
	}
}
