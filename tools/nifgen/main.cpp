// Generates a Skyrim SE/VR (BSVersion 100) dual-eye skinned beam mesh.
//
// Hierarchy:
//   HeatVisionBeam.nif: HeatVisionVisuals contains both skinned ribbons.
//   HeatVisionProjectile.nif: BeamEnd is the only child and marks the engine target.

#include <NifFile.hpp>
#include <Shaders.hpp>
#include <Skin.hpp>

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace fs = std::filesystem;

namespace
{
	constexpr float kPi = 3.14159265358979323846f;
	constexpr float kBindLength = 1024.0f;
	constexpr float kDefaultHalfIPD = 6.4f * 0.70f * 0.5f;  // Half of the default IPD in Skyrim units.

	void CreateModel(nifly::NifFile& nif, const char* name)
	{
		nif.Create(nifly::NiVersion::getSSE());
		auto root = std::make_unique<nifly::BSFadeNode>();
		root->name.get() = name;
		root->flags = 14;
		nif.GetHeader().ReplaceBlock(0, std::move(root));
	}

	// Build a 3-plane crossed ribbon (star cross-section at 0, 60, 120 deg around +Y)
	// extending from y = 0 to y = kBindLength.
	// Using crossed ribbons guarantees smooth radial alpha falloff from every VR view angle.
	void BuildCrossedRibbon(
		float halfWidth,
		float vRepeat,
		std::vector<nifly::Vector3>& outVerts,
		std::vector<nifly::Triangle>& outTris,
		std::vector<nifly::Vector2>& outUVs,
		std::vector<nifly::Vector3>& outNormals,
		std::vector<bool>& outIsEndVertex)
	{
		outVerts.clear();
		outTris.clear();
		outUVs.clear();
		outNormals.clear();
		outIsEndVertex.clear();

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
			outIsEndVertex.push_back(false);

			outVerts.emplace_back(cx * halfWidth, 0.0f, cz * halfWidth);
			outUVs.emplace_back(1.0f, 0.0f);
			outNormals.emplace_back(nx, 0.0f, nz);
			outIsEndVertex.push_back(false);

			// End edge (y = kBindLength)
			outVerts.emplace_back(-cx * halfWidth, kBindLength, -cz * halfWidth);
			outUVs.emplace_back(0.0f, vRepeat);
			outNormals.emplace_back(nx, 0.0f, nz);
			outIsEndVertex.push_back(true);

			outVerts.emplace_back(cx * halfWidth, kBindLength, cz * halfWidth);
			outUVs.emplace_back(1.0f, vRepeat);
			outNormals.emplace_back(nx, 0.0f, nz);
			outIsEndVertex.push_back(true);

			outTris.emplace_back(base + 0, base + 1, base + 2);
			outTris.emplace_back(base + 1, base + 3, base + 2);
		}
	}

	void AddBeamLayer(
		nifly::NifFile& nif,
		nifly::NiNode* visualRoot,
		const std::string& shapeName,
		const std::string& startBoneName,
		const std::string& endBoneName,
		float halfWidth,
		float vRepeat,
		const nifly::Color4& baseColor,
		float baseColorScale)
	{
		std::vector<nifly::Vector3> verts;
		std::vector<nifly::Triangle> tris;
		std::vector<nifly::Vector2> uvs;
		std::vector<nifly::Vector3> normals;
		std::vector<bool> isEnd;

		auto* start = nif.FindBlockByName<nifly::NiNode>(startBoneName);
		auto* end = nif.FindBlockByName<nifly::NiNode>(endBoneName);
		if (!start || !end) {
			throw std::runtime_error("Missing bone node for shape: " + shapeName);
		}
		const auto& startPosition = start->GetTransformToParent().translation;
		const auto& endPosition = end->GetTransformToParent().translation;

		BuildCrossedRibbon(halfWidth, vRepeat, verts, tris, uvs, normals, isEnd);
		for (auto& vertex : verts) {
			vertex.x += startPosition.x;
		}

		nifly::NiShape* shape = nif.CreateShapeFromData(shapeName, &verts, &tris, &uvs, &normals);
		if (!shape) {
			throw std::runtime_error("Failed to create shape: " + shapeName);
		}
		nif.SetParentNode(shape, visualRoot);

		// Replace default BSLightingShaderProperty with additive BSEffectShaderProperty
		nif.DeleteShader(shape);
		auto effectShader = std::make_unique<nifly::BSEffectShaderProperty>();
		effectShader->name.get() = shapeName + "_Shader";

		// Shader flags 1: Skinned (1<<1) | ZBuffer_Test (1<<31)
		effectShader->shaderFlags1 = (1u << 1) | (1u << 31);
		// Shader flags 2: Double_Sided (1<<4) (NO ZBuffer_Write so additive beams never occlude each other)
		effectShader->shaderFlags2 = (1u << 4);

		effectShader->uvOffset = nifly::Vector2(0.0f, 0.0f);
		effectShader->uvScale = nifly::Vector2(1.0f, 1.0f);
		effectShader->sourceTexture.get() = "textures\\magic\\heatvisionvr\\heatvisionbeam.dds";
		// textureClampMode: 1 = CLAMP_S_WRAP_T (clamp U edges cleanly, tile V along length)
		effectShader->textureClampMode = 1;
		effectShader->falloffStartAngle = 1.0f;
		effectShader->falloffStopAngle = 1.0f;
		effectShader->falloffStartOpacity = 1.0f;
		effectShader->falloffStopOpacity = 1.0f;
		effectShader->baseColor = baseColor;
		effectShader->baseColorScale = baseColorScale;
		effectShader->softFalloffDepth = 16.0f;

		const uint32_t shaderRef = nif.GetHeader().AddBlock(std::move(effectShader));
		shape->ShaderPropertyRef()->index = shaderRef;

		// Additive NiAlphaProperty:
		//   Bit 0     = 1 (Alpha Blend Enable)
		//   Bits 1-4  = 6 (Src Blend = SRC_ALPHA)
		//   Bits 5-8  = 1 (Dst Blend = ONE -> pure additive laser glow)
		//   Bit 9     = 0 (Alpha Test OFF)
		//   Bit 13    = 1 (No Sorter)
		//   flags = 1 | (6 << 1) | (1 << 5) | (1 << 13) = 1 + 12 + 32 + 8192 = 8237?
		//   Standard Skyrim additive FX flag = 4845 (0x12ED):
		//     bit0=1, src=6 (SRC_ALPHA), dst=7 (INV_SRC_ALPHA) is 4845;
		//     pure additive SRC_ALPHA (6) + ONE (1) with threshold 0 is 4333 (0x10ED) or 4141 (0x102D):
		//     Let's compute explicitly:
		//       enableBlend (1) | (6 << 1) | (1 << 5) | (0 << 9) | (0 << 10) | (1 << 12) = 1 + 12 + 32 + 4096 = 4141?
		//     Wait: bits 10-12 = test func (4 = GREATER -> 4 << 10 = 4096).
		//     So flags = 1 | (6 << 1) | (1 << 5) | (4 << 10) = 4141 (0x102D)!
		auto alphaProp = std::make_unique<nifly::NiAlphaProperty>();
		alphaProp->flags = static_cast<uint16_t>(1u | (6u << 1) | (1u << 5) | (4u << 10));
		alphaProp->threshold = 0;
		nif.AssignAlphaProperty(shape, std::move(alphaProp));

		// Enable 2-bone skinning (Start bone + End bone)
		nif.CreateSkinning(shape);

		// Convert BSDismemberSkinInstance to standard NiSkinInstance (non-armor FX mesh)
		auto* skinRef = shape->SkinInstanceRef();
		if (skinRef && !skinRef->IsEmpty()) {
			auto* dsi = nif.GetHeader().GetBlock<nifly::BSDismemberSkinInstance>(skinRef->index);
			if (dsi) {
				auto nsi = std::make_unique<nifly::NiSkinInstance>();
				nsi->dataRef = dsi->dataRef;
				nsi->skinPartitionRef = dsi->skinPartitionRef;
				nsi->targetRef.index = nif.GetBlockID(visualRoot);
				nsi->boneRefs = dsi->boneRefs;
				nif.GetHeader().ReplaceBlock(skinRef->index, std::move(nsi));
			}
		}

		// Bind to [startBone, endBone]
		std::vector<int> boneIds = {
			static_cast<int>(nif.GetBlockID(start)),
			static_cast<int>(nif.GetBlockID(end))
		};
		nif.SetShapeBoneIDList(shape, boneIds);

		// Subtract each bind position so the bone moves its ribbon edge without an extra IPD offset.
		nifly::MatTransform globalToSkin;
		globalToSkin.Clear();
		nif.SetShapeTransformGlobalToSkin(shape, globalToSkin);

		nifly::MatTransform startSkinToBone;
		startSkinToBone.Clear();
		startSkinToBone.translation = startPosition * -1.0f;
		nif.SetShapeTransformSkinToBone(shape, 0, startSkinToBone);

		nifly::MatTransform endSkinToBone;
		endSkinToBone.Clear();
		endSkinToBone.translation = endPosition * -1.0f;
		nif.SetShapeTransformSkinToBone(shape, 1, endSkinToBone);

		// Assign exact 1.0 weights per vertex (start ring -> bone 0, end ring -> bone 1)
		for (uint16_t vi = 0; vi < static_cast<uint16_t>(verts.size()); ++vi) {
			std::vector<uint8_t> bIds = { static_cast<uint8_t>(isEnd[vi] ? 1 : 0) };
			std::vector<float> bWeights = { 1.0f };
			nif.SetShapeVertWeights(shapeName, vi, bIds, bWeights);
		}

		nif.UpdateSkinPartitions(shape);

		// Set generous bounding spheres so VR frustum culling never clips long beams
		nifly::BoundingSphere bigBounds(nifly::Vector3(startPosition.x, kBindLength * 0.5f, 0.0f), 4096.0f);
		shape->SetBounds(bigBounds);
		bigBounds.center = nifly::Vector3();
		nif.SetShapeBoneBounds(shapeName, 0, bigBounds);
		nif.SetShapeBoneBounds(shapeName, 1, bigBounds);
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
		CreateModel(nif, "HeatVisionBeam");
		auto* rootNode = nif.GetRootNode();

		nifly::MatTransform endXform;
		endXform.Clear();
		endXform.translation = nifly::Vector3(0.0f, kBindLength, 0.0f);

		nifly::MatTransform identity;
		identity.Clear();
		auto* visualRoot = nif.AddNode("HeatVisionVisuals", identity, rootNode);
		visualRoot->flags |= 1u;  // App culled until the DLL positions the beams.

		// Classic Superman crimson heat vision: white-hot core + blazing crimson outer halo
		const nifly::Color4 coreColor(1.0f, 0.35f, 0.25f, 1.0f);
		const nifly::Color4 glowColor(1.0f, 0.03f, 0.01f, 0.70f);

		for (const std::string side : { "Left", "Right" }) {
			const float x = side == "Left" ? -kDefaultHalfIPD : kDefaultHalfIPD;
			auto startBind = identity;
			startBind.translation.x = x;
			auto endBind = endXform;
			endBind.translation.x = x;
			nif.AddNode(side + "Start", startBind, visualRoot);
			nif.AddNode(side + "End", endBind, visualRoot);
			AddBeamLayer(nif, visualRoot, side + "BeamCore", side + "Start", side + "End", 0.95f, 8.0f, coreColor, 3.8f);
			AddBeamLayer(nif, visualRoot, side + "BeamGlow", side + "Start", side + "End", 2.80f, 4.0f, glowColor, 2.4f);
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
		if (shapes.size() != 4) {
			std::cerr << "[ERR] Expected 4 beam shapes, found " << shapes.size() << "\n";
			return 1;
		}
		auto* visualGroup = verify.FindBlockByName<nifly::NiNode>("HeatVisionVisuals");
		if (!visualGroup || verify.GetParentNode(visualGroup) != verify.GetRootNode() ||
			!(visualGroup->flags & 1u) || verify.FindBlockByName<nifly::NiNode>("BeamEnd")) {
			throw std::runtime_error("Invalid camera beam hierarchy");
		}

		for (const std::string side : { "Left", "Right" }) {
			auto* start = verify.FindBlockByName<nifly::NiNode>(side + "Start");
			auto* end = verify.FindBlockByName<nifly::NiNode>(side + "End");
			const float x = side == "Left" ? -kDefaultHalfIPD : kDefaultHalfIPD;
			if (!start || !end || verify.GetParentNode(start) != visualGroup ||
				verify.GetParentNode(end) != visualGroup ||
				start->GetTransformToParent().translation.x != x ||
				end->GetTransformToParent().translation.x != x) {
				throw std::runtime_error("Invalid " + side + " beam bones");
			}
			const std::vector<int> expectedBones = {
				static_cast<int>(verify.GetBlockID(start)),
				static_cast<int>(verify.GetBlockID(end))
			};
			for (const char* layer : { "Core", "Glow" }) {
				auto* shape = verify.FindBlockByName<nifly::BSTriShape>(side + "Beam" + layer);
				std::vector<int> bones;
				nifly::MatTransform startBind;
				nifly::MatTransform endBind;
				const auto* skin = shape ? verify.GetHeader().GetBlock<nifly::NiSkinInstance>(shape->SkinInstanceRef()) : nullptr;
				if (!skin || verify.GetHeader().GetBlock(skin->targetRef) != visualGroup ||
					verify.GetParentNode(shape) != visualGroup || verify.GetShapeBoneIDList(shape, bones) != 2 ||
					bones != expectedBones || !verify.GetShapeTransformSkinToBone(shape, 0, startBind) ||
					!verify.GetShapeTransformSkinToBone(shape, 1, endBind) ||
					startBind.translation != start->GetTransformToParent().translation * -1.0f ||
					endBind.translation != end->GetTransformToParent().translation * -1.0f) {
					throw std::runtime_error("Invalid skin binding for " + side + "Beam" + layer);
				}

				std::size_t startVertices = 0;
				std::size_t endVertices = 0;
				for (const auto& vertex : shape->vertData) {
					const bool atStart = vertex.vert.y == 0.0f;
					const bool atEnd = vertex.vert.y == kBindLength;
					if ((!atStart && !atEnd) || vertex.weights[0] != 1.0f || vertex.weightBones[0] != atEnd) {
						throw std::runtime_error("Invalid skin weight for " + side + "Beam" + layer);
					}
					startVertices += atStart;
					endVertices += atEnd;
				}
				if (startVertices != 6 || endVertices != 6) {
					throw std::runtime_error("Invalid ribbon geometry for " + side + "Beam" + layer);
				}
			}
		}

		std::cout << "[OK] Generated and round-trip verified " << outPath
		          << " (" << fs::file_size(outPath) << " bytes, SSE BSVersion "
		          << verify.GetHeader().GetVersion().Stream() << ", "
		          << shapes.size() << " skinned beam shapes)\n";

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
