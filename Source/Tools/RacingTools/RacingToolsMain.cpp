// TakedownRushTools: an MCP server (JSON-RPC over stdio) for looking at the racing game's
// procedural content without running the game: the ten tracks (maps, racing lines, shortcut
// and layout checks), the cars and traffic (shaded renders from four sides, tuning numbers),
// the meshes (triangle counts, bounds, open edges, degenerate faces) and the palettes.
//
//   claude mcp add takedown-rush -- "<build>/TakedownRushTools.exe"
//
// Every image tool returns the PNG inline and, with "save", also writes it to that path.
#include "Engine/Systems/Tooling/ImageEncoding.h"
#include "Engine/Systems/Tooling/Json.h"
#include "Engine/Systems/Tooling/Runtime/ToolTransports.h"
#include "Engine/Systems/Tooling/ToolServer.h"
#include "Game/Racing/CarModel.h"
#include "Game/Racing/RaceTypes.h"
#include "Game/Racing/CourseAudit.h"
#include "Game/Racing/SceneryProps.h"
#include "Game/Racing/RaceCommands.h"
#include "Game/Racing/SetPieceModels.h"
#include "Game/Racing/Byways.h"
#include "Game/Racing/CourseFile.h"
#include "Game/Racing/Track.h"
#include "Game/Racing/TrackMap.h"
#include "Game/Racing/TrackScenery.h"
#include "Game/Racing/ZFightCheck.h"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <cmath>
#include <map>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#undef far
#undef near
#endif

using namespace Game::Racing;
using Swim::Tooling::Json;
using Swim::Tooling::ToolError;

namespace
{

	// --- Little helpers ----------------------------------------------------------------------

	Json Vec(const glm::vec3& v)
	{
		Json out = Json::MakeArray();
		out.Push(std::round(v.x * 1000.0f) / 1000.0f);
		out.Push(std::round(v.y * 1000.0f) / 1000.0f);
		out.Push(std::round(v.z * 1000.0f) / 1000.0f);
		return out;
	}

	int IntArg(const Json& args, const char* key, int fallback)
	{
		const Json* found = args.Find(key);
		return found ? static_cast<int>(found->AsNumber(fallback)) : fallback;
	}

	bool BoolArg(const Json& args, const char* key, bool fallback)
	{
		const Json* found = args.Find(key);
		return found && found->IsBool() ? found->AsBool() : fallback;
	}

	std::string StringArg(const Json& args, const char* key)
	{
		const Json* found = args.Find(key);
		return found ? found->AsString(std::string_view{}) : std::string();
	}

	Json Schema(std::initializer_list<std::pair<const char*, Json>> properties)
	{
		Json schema = Json::MakeObject();
		schema["type"] = "object";
		Json props = Json::MakeObject();

		for (const auto& [name, property] : properties)
		{
			props[name] = property;
		}

		schema["properties"] = props;
		return schema;
	}

	Json Prop(const char* type, const char* description)
	{
		Json p = Json::MakeObject();
		p["type"] = type;
		p["description"] = description;
		return p;
	}

	// Attaches the PNG to the result (and saves it when asked).
	void AttachImage(Json& result, const Swim::Tooling::Image& image, const std::string& save)
	{
		const auto png = Swim::Tooling::EncodePng(image);

		if (!save.empty())
		{
			const bool ok = Swim::Tooling::WritePng(std::filesystem::path(std::u8string(save.begin(), save.end())), image);
			result["saved"] = ok ? Json(save) : Json("failed to write " + save);
		}

		Json content = Json::MakeArray();
		content.Push(Swim::Tooling::ImageContent(png));
		result["$content"] = content;
	}

	const char* StyleName(BodyStyle style)
	{
		static const char* names[] = { "Hatch", "Coupe", "Muscle", "Super", "HotRod", "Monster", "Pickup", "Rally", "GrandTourer", "Interceptor",
			"Sedan", "Van", "Bus", "Truck", "Taxi" };
		const auto index = static_cast<std::size_t>(style);
		return index < std::size(names) ? names[index] : "?";
	}

	BodyStyle ParseStyle(const Json& args)
	{
		const std::string name = StringArg(args, "style");

		if (!name.empty())
		{
			for (int i = 0; i < static_cast<int>(BodyStyle::Count); ++i)
			{
				std::string a = StyleName(static_cast<BodyStyle>(i));
				std::string b = name;
				std::transform(a.begin(), a.end(), a.begin(), ::tolower);
				std::transform(b.begin(), b.end(), b.begin(), ::tolower);

				if (a == b)
				{
					return static_cast<BodyStyle>(i);
				}
			}

			throw ToolError("Unknown style '" + name + "'. Styles: Hatch Coupe Muscle Super HotRod Monster Pickup Rally GrandTourer Interceptor Sedan Van Bus Truck Taxi");
		}

		const int car = IntArg(args, "car", 0);

		if (car < 0 || car >= CarTypeCount)
		{
			throw ToolError("car must be 0.." + std::to_string(CarTypeCount - 1));
		}

		return GetCarType(car).Style;
	}

	const Track& CachedTrack(int index, double* seconds = nullptr)
	{
		static std::map<int, std::unique_ptr<Track>> tracks;
		static std::map<int, double> times;

		if (index < 0 || index >= CourseCount)
		{
			throw ToolError("track must be 0.." + std::to_string(CourseCount - 1) + " (10 and up: the other route)");
		}

		auto& slot = tracks[index];

		if (!slot)
		{
			const auto start = std::chrono::steady_clock::now();
			slot = std::make_unique<Track>();
			slot->Generate(GetCourse(index));
			times[index] = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
		}

		if (seconds)
		{
			*seconds = times[index];
		}

		return *slot;
	}

	// --- A small software renderer for meshes ------------------------------------------------

	struct Canvas
	{
		int W = 0;
		int H = 0;
		std::vector<glm::vec3> Rgb;
		std::vector<float> Depth;

		Canvas(int w, int h) : W(w), H(h), Rgb(static_cast<std::size_t>(w * h)), Depth(static_cast<std::size_t>(w * h), 1e9f) {}

		Swim::Tooling::Image ToImage() const
		{
			Swim::Tooling::Image image;
			image.Width = static_cast<std::uint32_t>(W);
			image.Height = static_cast<std::uint32_t>(H);
			image.Rgba.resize(static_cast<std::size_t>(W * H * 4));

			for (std::size_t i = 0; i < Rgb.size(); ++i)
			{
				const glm::vec3 c = glm::clamp(glm::pow(Rgb[i] / (Rgb[i] + glm::vec3(0.85f)) * 1.85f, glm::vec3(1.0f / 2.2f)), 0.0f, 1.0f);
				image.Rgba[i * 4 + 0] = static_cast<std::uint8_t>(c.r * 255.0f);
				image.Rgba[i * 4 + 1] = static_cast<std::uint8_t>(c.g * 255.0f);
				image.Rgba[i * 4 + 2] = static_cast<std::uint8_t>(c.b * 255.0f);
				image.Rgba[i * 4 + 3] = 255;
			}

			return image;
		}
	};

	float Edge(const glm::vec2& a, const glm::vec2& b, const glm::vec2& c) { return (c.x - a.x) * (b.y - a.y) - (c.y - a.y) * (b.x - a.x); }

	glm::vec3 Texel(const TextureImage& t, glm::vec2 uv, bool srgb)
	{
		const int x = ((static_cast<int>(std::floor(uv.x * t.Width)) % t.Width) + t.Width) % t.Width;
		const int y = ((static_cast<int>(std::floor(uv.y * t.Height)) % t.Height) + t.Height) % t.Height;
		const glm::vec3 c = t.Get(x, y);
		return srgb ? glm::pow(c, glm::vec3(2.2f)) : c;
	}

	// One view of a mesh into a square cell; `scale` pixels per metre.
	void RenderView(Canvas& canvas, int ox, int oy, int size, const FlatMesh& mesh, float yaw, float pitch, const PaletteImages* palette, float scale,
		const glm::vec3& centre)
	{
		for (int y = 0; y < size; ++y)
		{
			for (int x = 0; x < size; ++x)
			{
				const float t = static_cast<float>(y) / static_cast<float>(size);
				canvas.Rgb[static_cast<std::size_t>((oy + y) * canvas.W + ox + x)] = glm::vec3(0.05f, 0.055f, 0.06f) * (1.4f - t);
			}
		}

		const auto data = mesh.ToMeshData(1.2f);
		const glm::mat3 ry(std::cos(yaw), 0, -std::sin(yaw), 0, 1, 0, std::sin(yaw), 0, std::cos(yaw));
		const glm::mat3 rx(1, 0, 0, 0, std::cos(pitch), std::sin(pitch), 0, -std::sin(pitch), std::cos(pitch));
		const glm::mat3 view = rx * ry;
		const glm::vec3 light = glm::normalize(glm::vec3(0.4f, 0.8f, -0.45f));

		for (std::size_t i = 0; i + 2 < data.Indices.size(); i += 3)
		{
			const Swim::Render::StandardVertex* v[3] = { &data.Vertices[data.Indices[i]], &data.Vertices[data.Indices[i + 1]], &data.Vertices[data.Indices[i + 2]] };
			glm::vec3 w[3];
			glm::vec2 s[3];

			for (int k = 0; k < 3; ++k)
			{
				const glm::vec3 p(v[k]->Position[0], v[k]->Position[1], v[k]->Position[2]);
				w[k] = view * (p - centre);
				s[k] = glm::vec2(static_cast<float>(ox) + static_cast<float>(size) * 0.5f + w[k].x * scale,
					static_cast<float>(oy) + static_cast<float>(size) * 0.5f - w[k].y * scale);
			}

			const auto normal = [&](int k) { return glm::vec3(v[k]->Normal[0], v[k]->Normal[1], v[k]->Normal[2]); };

			if ((view * (normal(0) + normal(1) + normal(2))).z > 0.4f)
			{
				continue;
			}

			const float area = Edge(s[0], s[1], s[2]);

			if (std::abs(area) < 1e-6f)
			{
				continue;
			}

			const int minX = std::max(ox, static_cast<int>(std::min({ s[0].x, s[1].x, s[2].x })));
			const int maxX = std::min(ox + size - 1, static_cast<int>(std::max({ s[0].x, s[1].x, s[2].x })) + 1);
			const int minY = std::max(oy, static_cast<int>(std::min({ s[0].y, s[1].y, s[2].y })));
			const int maxY = std::min(oy + size - 1, static_cast<int>(std::max({ s[0].y, s[1].y, s[2].y })) + 1);

			for (int y = minY; y <= maxY; ++y)
			{
				for (int x = minX; x <= maxX; ++x)
				{
					const glm::vec2 q(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f);
					const float a = Edge(s[1], s[2], q) / area;
					const float b = Edge(s[2], s[0], q) / area;
					const float g = Edge(s[0], s[1], q) / area;

					if (a < 0 || b < 0 || g < 0)
					{
						continue;
					}

					const float z = a * w[0].z + b * w[1].z + g * w[2].z;
					float& depth = canvas.Depth[static_cast<std::size_t>(y * canvas.W + x)];

					if (z >= depth)
					{
						continue;
					}

					depth = z;
					const glm::vec3 nw = glm::normalize(normal(0) * a + normal(1) * b + normal(2) * g + glm::vec3(0.0f, 1e-5f, 0.0f));
					const float lambert = std::max(0.0f, glm::dot(nw, light)) * 0.9f + 0.22f + 0.1f * nw.y;
					glm::vec3 color(0.6f);
					float rough = 0.6f;
					glm::vec3 emissive(0.0f);

					if (palette)
					{
						const glm::vec2 uv = a * glm::vec2(v[0]->TexCoord0[0], v[0]->TexCoord0[1]) + b * glm::vec2(v[1]->TexCoord0[0], v[1]->TexCoord0[1]) +
											 g * glm::vec2(v[2]->TexCoord0[0], v[2]->TexCoord0[1]);
						color = Texel(palette->Color, uv, true);
						rough = Texel(palette->Surface, uv, false).g;
						emissive = Texel(palette->Emissive, uv, true);
					}

					const float spec = (1.0f - rough) * 0.5f * std::pow(std::max(0.0f, -glm::reflect(-light, nw).z), 8.0f);
					canvas.Rgb[static_cast<std::size_t>(y * canvas.W + x)] = color * lambert + glm::vec3(spec) + emissive * 1.5f;
				}
			}
		}
	}

	// Four views (front three-quarter, rear three-quarter, side, top) in a 2 x 2 grid.
	Swim::Tooling::Image FourViews(const FlatMesh& mesh, const PaletteImages* palette, int cell)
	{
		Canvas canvas(cell * 2, cell * 2);
		const glm::vec3 lo = mesh.BoundsMin();
		const glm::vec3 hi = mesh.BoundsMax();
		const glm::vec3 centre = (lo + hi) * 0.5f;
		const float extent = std::max({ hi.x - lo.x, hi.y - lo.y, hi.z - lo.z, 0.1f });
		const float scale = static_cast<float>(cell) * 0.82f / extent;
		RenderView(canvas, 0, 0, cell, mesh, 2.4f, -0.4f, palette, scale, centre);
		RenderView(canvas, cell, 0, cell, mesh, -0.75f, -0.3f, palette, scale, centre);
		RenderView(canvas, 0, cell, cell, mesh, glm::half_pi<float>(), 0.0f, palette, scale, centre);
		RenderView(canvas, cell, cell, cell, mesh, 0.0f, -glm::half_pi<float>() + 0.001f, palette, scale, centre);
		return canvas.ToImage();
	}

	glm::vec3 StripeOf(const glm::vec3& paint)
	{
		return glm::dot(paint, glm::vec3(0.3f, 0.59f, 0.11f)) > 0.45f ? glm::vec3(0.04f) : glm::vec3(0.95f);
	}

	// Triangles, bounds, degenerate faces and edges used by only one triangle (holes).
	Json MeshStats(const FlatMesh& mesh)
	{
		const auto& vertices = mesh.Vertices();
		int degenerate = 0;
		std::map<std::tuple<long, long, long, long, long, long>, int> edges;
		std::map<int, int> swatches;
		const auto key = [](const glm::vec3& p) { return std::make_tuple(std::lround(p.x * 1000.0f), std::lround(p.y * 1000.0f), std::lround(p.z * 1000.0f)); };
		double area = 0.0;

		for (std::size_t i = 0; i + 2 < vertices.size(); i += 3)
		{
			const glm::vec3 a = vertices[i].Position;
			const glm::vec3 b = vertices[i + 1].Position;
			const glm::vec3 c = vertices[i + 2].Position;
			const float twice = glm::length(glm::cross(b - a, c - a));
			area += twice * 0.5;
			degenerate += twice < 1e-7f ? 1 : 0;
			++swatches[vertices[i].Swatch];
			const glm::vec3 corners[3] = { a, b, c };

			for (int e = 0; e < 3; ++e)
			{
				auto p = key(corners[e]);
				auto q = key(corners[(e + 1) % 3]);

				if (q < p)
				{
					std::swap(p, q);
				}

				++edges[std::tuple_cat(p, q)];
			}
		}

		int open = 0;

		for (const auto& [edge, count] : edges)
		{
			open += count == 1 ? 1 : 0;
		}

		Json out = Json::MakeObject();
		out["triangles"] = static_cast<int>(mesh.TriangleCount());
		out["boundsMin"] = Vec(mesh.BoundsMin());
		out["boundsMax"] = Vec(mesh.BoundsMax());
		out["size"] = Vec(mesh.BoundsMax() - mesh.BoundsMin());
		out["surfaceArea"] = std::round(area * 100.0) / 100.0;
		out["degenerateTriangles"] = degenerate;
		out["openEdges"] = open;
		out["swatchesUsed"] = static_cast<int>(swatches.size());
		return out;
	}

	// --- Tracks --------------------------------------------------------------------------------

	Json TrackStats(int index, bool deep)
	{
		double seconds = 0.0;
		const Track& track = CachedTrack(index, &seconds);
		const TrackTheme& theme = track.GetTheme();
		const TrackPath& main = track.Main();
		float lo = 1e9f;
		float hi = -1e9f;
		float maxCurve = 0.0f;
		float maxGrade = 0.0f;
		float gradeAt = 0.0f;
		float minSpeed = 1e9f;
		float lineTime = 0.0f;
		int tunnels = 0;
		int jumps = 0;
		bool inTunnel = false;

		for (std::size_t i = 0; i < main.Samples.size(); ++i)
		{
			const TrackSample& s = main.Samples[i];
			const TrackSample& n = main.Samples[(i + 1) % main.Samples.size()];
			lo = std::min(lo, s.Position.y);
			hi = std::max(hi, s.Position.y);
			maxCurve = std::max(maxCurve, std::abs(s.Curvature));
			// Grade over 10 m, away from the jumps: their ramps and drops (44 m up, a lip, 14 m
			// down) are steep on purpose, and cars fly over the drop.
			const std::size_t ahead = static_cast<std::size_t>(std::max(1.0f, 10.0f / main.Spacing));
			const TrackSample& far = main.Samples[(i + ahead) % main.Samples.size()];
			const float run = glm::length(glm::vec2(far.Position.x - s.Position.x, far.Position.z - s.Position.z));
			bool lip = false;

			const std::size_t around = static_cast<std::size_t>(30.0f / main.Spacing);

			for (std::size_t k = 0; k <= ahead + around * 2; ++k)
			{
				lip = lip || (main.Samples[(i + main.Samples.size() - around + k) % main.Samples.size()].Flags & TrackJump) != 0;
			}

			if (run > 0.01f && !lip)
			{
				const float grade = std::abs(far.Position.y - s.Position.y) / run;

				if (grade > maxGrade)
				{
					maxGrade = grade;
					gradeAt = s.Distance;
				}
			}

			(void)n;

			minSpeed = std::min(minSpeed, s.MaxSpeed);
			lineTime += main.Spacing / std::max(s.MaxSpeed, 5.0f);
			const bool tunnel = (s.Flags & TrackTunnel) != 0;
			tunnels += tunnel && !inTunnel ? 1 : 0;
			inTunnel = tunnel;
			jumps += (s.Flags & TrackJump) && !(main.Samples[(i + main.Samples.size() - 1) % main.Samples.size()].Flags & TrackJump) ? 1 : 0;
		}

		Json out = Json::MakeObject();
		out["index"] = index;
		out["name"] = theme.Name;
		out["region"] = theme.Region;
		out["generateSeconds"] = std::round(seconds * 1000.0) / 1000.0;
		out["lengthMetres"] = std::round(main.Length);
		out["samples"] = static_cast<int>(main.Samples.size());
		out["lanesPerSide"] = theme.LanesPerSide;
		out["elevationRange"] = std::round((hi - lo) * 10.0f) / 10.0f;
		out["maxGradePercent"] = std::round(maxGrade * 1000.0f) / 10.0f;
		out["maxGradeAtMetres"] = std::round(gradeAt);
		out["tightestRadius"] = maxCurve > 0.0f ? std::round(1.0f / maxCurve) : 0.0f;
		out["slowestCornerKmh"] = std::round(minSpeed * 3.6f);
		out["idealLapSeconds"] = std::round(lineTime * 10.0f) / 10.0f;
		out["tunnels"] = tunnels;
		out["jumps"] = jumps;
		out["night"] = theme.Night;
		out["rain"] = theme.Rain;
		out["snow"] = theme.Snow;
		Json branches = Json::MakeArray();

		for (int p = 1; p < track.GetPathCount(); ++p)
		{
			const TrackPath& path = track.GetPath(p);
			Json b = Json::MakeObject();
			b["length"] = std::round(path.Length);
			b["mainSpan"] = std::round(path.MainSpan);
			b["saves"] = std::round(path.MainSpan - path.Length);
			b["side"] = path.Side > 0 ? "right" : "left";
			b["covered"] = path.Covered;
			// Do its ends meet the main road?
			const glm::vec3 entry = main.Samples[static_cast<std::size_t>(path.EntryIndex) % main.Samples.size()].Position;
			const glm::vec3 exit = main.Samples[static_cast<std::size_t>(path.ExitIndex) % main.Samples.size()].Position;
			b["entryGap"] = std::round(glm::distance(path.Samples.front().Position, entry) * 10.0f) / 10.0f;
			b["exitGap"] = std::round(glm::distance(path.Samples.back().Position, exit) * 10.0f) / 10.0f;

			// The junctions, each end's last 80 m: how sharply it turns and changes grade, how
			// far it banks, how far it stands off the main road's surface where they overlap,
			// and how close a jump lip on the main road is.
			const auto junction = [&](bool atExit)
			{
				Json j = Json::MakeObject();
				const auto& s = path.Samples;
				const int m = static_cast<int>(s.size());
				const int reach = std::min(m - 1, static_cast<int>(80.0f / path.Spacing));
				const int step = std::max(1, static_cast<int>(10.0f / path.Spacing));
				float turn = 0.0f;
				float gradeChange = 0.0f;
				float bank = 0.0f;
				float step2 = 0.0f;
				float worstAt = 0.0f;

				for (int r = 0; r + step < reach; ++r)
				{
					const int k = atExit ? m - 1 - r : r;
					const int k2 = atExit ? k - step : k + step;
					const glm::vec3 f0 = s[static_cast<std::size_t>(k)].Forward;
					const glm::vec3 f1 = s[static_cast<std::size_t>(k2)].Forward;
					const float a0 = std::atan2(f0.x, -f0.z);
					const float a1 = std::atan2(f1.x, -f1.z);
					float d = std::abs(a1 - a0);
					d = std::min(d, 6.2831853f - d);
					turn = std::max(turn, glm::degrees(d));
					const float g0 = f0.y / std::max(glm::length(glm::vec2(f0.x, f0.z)), 1e-3f);
					const float g1 = f1.y / std::max(glm::length(glm::vec2(f1.x, f1.z)), 1e-3f);
					gradeChange = std::max(gradeChange, std::abs(g1 - g0) * 100.0f);
					bank = std::max(bank, glm::degrees(std::acos(std::clamp(s[static_cast<std::size_t>(k)].Up.y, -1.0f, 1.0f))));
					// Height against the main road's surface across the branch's width.
					const glm::vec3 c = s[static_cast<std::size_t>(k)].Position;

					for (const float across : { -1.0f, -0.5f, 0.0f, 0.5f, 1.0f })
					{
						const glm::vec3 p = c + s[static_cast<std::size_t>(k)].Right * (across * s[static_cast<std::size_t>(k)].HalfWidth);
						float best = 1e9f;
						std::size_t nearest = 0;

						for (std::size_t i = 0; i < main.Samples.size(); ++i)
						{
							const float dd = glm::length(glm::vec2(main.Samples[i].Position.x - p.x, main.Samples[i].Position.z - p.z));

							if (dd < best)
							{
								best = dd;
								nearest = i;
							}
						}

						const TrackSample& q = main.Samples[nearest];
						const glm::vec3 off = p - q.Position;
						const float lateral = glm::dot(glm::vec3(off.x, 0.0f, off.z), glm::normalize(glm::vec3(q.Right.x, 0.0f, q.Right.z)));

						if (std::abs(lateral) < q.HalfWidth && std::abs(glm::dot(off, q.Forward)) < path.Spacing)
						{
							const float surface = q.Position.y - (q.Up.x * off.x + q.Up.z * off.z) / std::max(q.Up.y, 0.2f);

							if (std::abs(p.y - surface) > step2)
							{
								step2 = std::abs(p.y - surface);
								worstAt = static_cast<float>(r) * path.Spacing;
							}
						}
					}
				}

				const int index = atExit ? path.ExitIndex : path.EntryIndex;
				float lip = 1e9f;

				for (std::size_t i = 0; i < main.Samples.size(); ++i)
				{
					if (main.Samples[i].Flags & TrackJump)
					{
						const int d = std::abs(static_cast<int>(i) - index);
						lip = std::min(lip, static_cast<float>(std::min<int>(d, static_cast<int>(main.Samples.size()) - d)) * main.Spacing);
					}
				}

				j["turnPer10m"] = std::round(turn * 10.0f) / 10.0f;
				j["gradeChangePer10m"] = std::round(gradeChange * 10.0f) / 10.0f;
				j["bankDeg"] = std::round(bank * 10.0f) / 10.0f;
				j["surfaceStep"] = std::round(step2 * 100.0f) / 100.0f;
				j["surfaceStepAt"] = std::round(worstAt);
				j["jumpLipMetres"] = lip > 1e8f ? -1.0f : std::round(lip);
				j["mainIndex"] = index;
				return j;
			};
			b["entry"] = junction(false);
			b["exit"] = junction(true);
			branches.Push(b);
		}

		out["shortcuts"] = branches;

		if (deep)
		{
			// Places where the road passes over or through itself without a bridge.
			Json problems = Json::MakeArray();
			const std::size_t n = main.Samples.size();

			for (std::size_t i = 0; i < n; i += 2)
			{
				for (std::size_t j = i + 2; j < n; j += 2)
				{
					const float along = std::min(std::abs(main.Samples[i].Distance - main.Samples[j].Distance),
						main.Length - std::abs(main.Samples[i].Distance - main.Samples[j].Distance));

					if (along < 80.0f)
					{
						continue;
					}

					const TrackSample& a = main.Samples[i];
					const TrackSample& b = main.Samples[j];
					const float flat = glm::length(glm::vec2(a.Position.x - b.Position.x, a.Position.z - b.Position.z));
					const bool bridged = (a.Flags & TrackBridge) || (b.Flags & TrackBridge);

					if (flat < a.HalfWidth + b.HalfWidth && (std::abs(a.Position.y - b.Position.y) < 7.0f || !bridged))
					{
						Json p = Json::MakeObject();
						p["kind"] = "overlap";
						p["at"] = Vec(a.Position);
						p["distances"] = Json(Json::Array{ Json(std::round(a.Distance)), Json(std::round(b.Distance)) });
						p["verticalGap"] = std::round(std::abs(a.Position.y - b.Position.y) * 10.0f) / 10.0f;
						problems.Push(p);
						j += 40; // One report per crossing.
					}
				}

				if (problems.Size() > 20)
				{
					break;
				}
			}

			out["problems"] = problems;
		}

		return out;
	}

	Json CarStatsJson(int index)
	{
		const CarType& type = GetCarType(index);
		const CarTuning tuning = MakeTuning(type.Stats, type.Style);
		Json out = Json::MakeObject();
		out["index"] = index;
		out["name"] = type.Name;
		out["tagline"] = type.Tagline;
		out["style"] = StyleName(type.Style);
		Json stats = Json::MakeObject();

		for (int i = 0; i < CarStats::Count; ++i)
		{
			stats[CarStats::Name(i)] = type.Stats[i];
		}

		out["stats"] = stats;
		out["statTotal"] = type.Stats.Total();
		Json t = Json::MakeObject();
		t["topSpeedKmh"] = std::round(tuning.TopSpeed * 3.6f);
		t["boostSpeedKmh"] = std::round(tuning.BoostSpeed * 3.6f);
		t["accel"] = tuning.Accel;
		t["grip"] = tuning.Grip;
		t["turnRate"] = tuning.TurnRate;
		t["massKg"] = std::round(tuning.Mass);
		t["takedownPower"] = tuning.TakedownPower;
		t["boostDrainPerSecond"] = tuning.BoostDrain;
		t["halfExtents"] = Vec(tuning.HalfExtents);
		out["tuning"] = t;
		return out;
	}


	// --- Live game captures ------------------------------------------------------------------

	std::filesystem::path ToolDirectory()
	{
#ifdef _WIN32
		wchar_t buffer[MAX_PATH]{};
		GetModuleFileNameW(nullptr, buffer, MAX_PATH);
		return std::filesystem::path(buffer).parent_path();
#else
		return std::filesystem::current_path();
#endif
	}

	// Reads a binary PPM (P6), as the engine's `capture` command writes it.
	bool ReadPpm(const std::filesystem::path& path, Swim::Tooling::Image& image)
	{
		std::ifstream file(path, std::ios::binary);
		std::string magic;
		std::uint32_t width = 0;
		std::uint32_t height = 0;
		int maximum = 0;

		if (!(file >> magic >> width >> height >> maximum) || magic != "P6" || !width || !height)
		{
			return false;
		}

		file.get();
		std::vector<char> rgb(std::size_t(width) * height * 3);

		if (!file.read(rgb.data(), static_cast<std::streamsize>(rgb.size())))
		{
			return false;
		}

		image.Width = width;
		image.Height = height;
		image.Rgba.resize(std::size_t(width) * height * 4);

		for (std::size_t i = 0; i < std::size_t(width) * height; ++i)
		{
			image.Rgba[i * 4] = static_cast<std::uint8_t>(rgb[i * 3]);
			image.Rgba[i * 4 + 1] = static_cast<std::uint8_t>(rgb[i * 3 + 1]);
			image.Rgba[i * 4 + 2] = static_cast<std::uint8_t>(rgb[i * 3 + 2]);
			image.Rgba[i * 4 + 3] = 255;
		}

		return true;
	}

	// Runs the game with these arguments and waits (up to `timeout` seconds) for it to quit.
	int RunGame(const std::vector<std::string>& arguments, double timeout, std::string& error)
	{
#ifdef _WIN32
		const std::filesystem::path exe = ToolDirectory() / "Swim Engine.exe";

		if (!std::filesystem::exists(exe))
		{
			error = "game not found at " + exe.string();
			return -1;
		}

		std::wstring line = L"\"" + exe.wstring() + L"\"";

		for (const std::string& argument : arguments)
		{
			std::wstring wide(argument.begin(), argument.end());
			line += L" \"" + wide + L"\"";
		}

		STARTUPINFOW startup{};
		startup.cb = sizeof(startup);
		startup.dwFlags = STARTF_USESHOWWINDOW | STARTF_USESTDHANDLES;
		startup.wShowWindow = SW_SHOWNOACTIVATE;
		startup.hStdInput = nullptr;
		startup.hStdOutput = nullptr; // Our stdout is the MCP channel: the game must not write to it.
		startup.hStdError = nullptr;
		PROCESS_INFORMATION process{};
		std::vector<wchar_t> mutableLine(line.begin(), line.end());
		mutableLine.push_back(L'\0');
		const std::wstring directory = exe.parent_path().wstring();

		if (!CreateProcessW(nullptr, mutableLine.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, directory.c_str(), &startup, &process))
		{
			error = "could not start the game";
			return -1;
		}

		const DWORD waited = WaitForSingleObject(process.hProcess, static_cast<DWORD>(timeout * 1000.0));

		if (waited == WAIT_TIMEOUT)
		{
			TerminateProcess(process.hProcess, 1);
			error = "the game did not quit in time (killed)";
		}

		DWORD code = 0;
		GetExitCodeProcess(process.hProcess, &code);
		CloseHandle(process.hThread);
		CloseHandle(process.hProcess);
		return static_cast<int>(code);
#else
		(void)arguments;
		(void)timeout;
		error = "racing_capture runs the Windows build only";
		return -1;
#endif
	}

	void RegisterTools(Swim::Tooling::ToolServer& server)
	{
		server.Register({ "racing_list", "Lists the 10 tracks (name, region, environment) and the 10 car types with their stat sliders and derived tuning.",
			Schema({}),
			[](const Json&)
			{
				Json out = Json::MakeObject();
				Json tracks = Json::MakeArray();

				for (int i = 0; i < TrackCount; ++i)
				{
					const TrackTheme& theme = GetTrackTheme(i);
					Json t = Json::MakeObject();
					t["index"] = i;
					t["name"] = theme.Name;
					t["region"] = theme.Region;
					t["lanesPerSide"] = theme.LanesPerSide;
					t["shortcuts"] = theme.Shortcuts;
					t["tunnels"] = theme.Tunnels;
					t["jumps"] = theme.Jumps;
					t["night"] = theme.Night;
					t["rain"] = theme.Rain;
					t["snow"] = theme.Snow;
					tracks.Push(t);
				}

				out["tracks"] = tracks;
				Json cars = Json::MakeArray();

				for (int i = 0; i < CarTypeCount; ++i)
				{
					cars.Push(CarStatsJson(i));
				}

				out["cars"] = cars;
				return out;
			} });

		server.Register({ "racing_track",
			"Generates a track (0-9) and returns its stats (length, elevation, grades, tightest corner, ideal lap, tunnels, jumps, each shortcut's "
			"length, saving and how well its ends meet the main road, and self-overlaps without a bridge) with a top-down map. racing_line colours the "
			"AI line by speed.",
			Schema({ { "track", Prop("integer", "Track index 0-9") }, { "size", Prop("integer", "Map size in pixels (default 768)") },
				{ "racing_line", Prop("boolean", "Draw the racing line coloured by speed") }, { "save", Prop("string", "Also write the PNG here") } }),
			[](const Json& args)
			{
				const int index = IntArg(args, "track", 0);
				Json out = TrackStats(index, true);
				TrackMapOptions options;
				options.Size = std::clamp(IntArg(args, "size", 768), 128, 2048);
				options.RacingLine = BoolArg(args, "racing_line", true);
				const TrackImage map = RenderTrackMap(CachedTrack(index), options);
				Swim::Tooling::Image image;
				image.Width = static_cast<std::uint32_t>(map.Width);
				image.Height = static_cast<std::uint32_t>(map.Height);
				image.Rgba = map.Rgba;
				AttachImage(out, image, StringArg(args, "save"));
				return out;
			} });

		server.Register({ "racing_terrain",
			"Builds a track's terrain (no scene) and returns a shaded top-down height map with the roads drawn over it (main loop red, "
			"shortcuts and ramps blue), with the height range and the steepest ground (cliff cells) found off the road.",
			Schema({ { "track", Prop("integer", "Track index 0-9") }, { "size", Prop("integer", "Map size in pixels (default 768)") },
				{ "save", Prop("string", "Also write the PNG here") } }),
			[](const Json& args)
			{
				const int index = std::clamp(IntArg(args, "track", 0), 0, CourseCount - 1);
				const Track& track = CachedTrack(index);
				TrackScenery terrain;
				terrain.BuildTerrain(track);
				const glm::vec2 origin = terrain.FieldOrigin();
				const glm::vec2 extent = terrain.FieldSize();
				const int size = std::clamp(IntArg(args, "size", 768), 128, 2048);
				const float metres = std::max(extent.x, extent.y) / static_cast<float>(size);
				const int w = std::max(1, static_cast<int>(extent.x / metres));
				const int h = std::max(1, static_cast<int>(extent.y / metres));
				std::vector<float> height(static_cast<std::size_t>(w * h));
				float lo = 1e9f;
				float hi = -1e9f;

				for (int y = 0; y < h; ++y)
				{
					for (int x = 0; x < w; ++x)
					{
						const float v = terrain.GroundHeight(origin.x + (static_cast<float>(x) + 0.5f) * metres, origin.y + (static_cast<float>(y) + 0.5f) * metres);
						height[static_cast<std::size_t>(y * w + x)] = v;
						lo = std::min(lo, v);
						hi = std::max(hi, v);
					}
				}

				Swim::Tooling::Image image;
				image.Width = static_cast<std::uint32_t>(w);
				image.Height = static_cast<std::uint32_t>(h);
				image.Rgba.assign(static_cast<std::size_t>(w * h * 4), 255);
				int cliffs = 0;
				float steepest = 0.0f;
				const glm::vec3 sun = glm::normalize(glm::vec3(-1.0f, 1.6f, -1.0f));

				for (int y = 0; y < h; ++y)
				{
					for (int x = 0; x < w; ++x)
					{
						const auto at = [&](int a, int b) { return height[static_cast<std::size_t>(std::clamp(b, 0, h - 1) * w + std::clamp(a, 0, w - 1))]; };
						const float dx = (at(x + 1, y) - at(x - 1, y)) / (2.0f * metres);
						const float dz = (at(x, y + 1) - at(x, y - 1)) / (2.0f * metres);
						const float slope = std::sqrt(dx * dx + dz * dz);
						const float d = track.DistanceToRoad(glm::vec3(origin.x + (static_cast<float>(x) + 0.5f) * metres, 0.0f, origin.y + (static_cast<float>(y) + 0.5f) * metres));

						if (d > 25.0f && d < 1e5f)
						{
							steepest = std::max(steepest, slope);
							cliffs += slope > 1.5f ? 1 : 0;
						}

						const float shade = std::clamp(glm::dot(glm::normalize(glm::vec3(-dx, 1.0f, -dz)), sun), 0.0f, 1.0f);
						const float e = (at(x, y) - lo) / std::max(hi - lo, 1.0f);
						const glm::vec3 low(0.32f, 0.5f, 0.24f);
						const glm::vec3 high(0.85f, 0.78f, 0.62f);
						glm::vec3 c = glm::mix(low, high, e) * (0.35f + 0.75f * shade);

						if (slope > 1.5f)
						{
							c = glm::mix(c, glm::vec3(1.0f, 0.0f, 1.0f), 0.6f); // Cliffs in magenta.
						}

						std::uint8_t* px = &image.Rgba[static_cast<std::size_t>((y * w + x) * 4)];
						px[0] = static_cast<std::uint8_t>(std::clamp(c.r, 0.0f, 1.0f) * 255.0f);
						px[1] = static_cast<std::uint8_t>(std::clamp(c.g, 0.0f, 1.0f) * 255.0f);
						px[2] = static_cast<std::uint8_t>(std::clamp(c.b, 0.0f, 1.0f) * 255.0f);
					}
				}

				for (int p = 0; p < track.GetPathCount(); ++p)
				{
					for (const auto& sample : track.GetPath(p).Samples)
					{
						const int x = static_cast<int>((sample.Position.x - origin.x) / metres);
						const int y = static_cast<int>((sample.Position.z - origin.y) / metres);

						if (x < 0 || y < 0 || x >= w || y >= h)
						{
							continue;
						}

						std::uint8_t* px = &image.Rgba[static_cast<std::size_t>((y * w + x) * 4)];
						const bool tunnel = (sample.Flags & TrackTunnel) != 0;
						px[0] = p == 0 ? 230 : 40;
						px[1] = tunnel ? 230 : 30;
						px[2] = p == 0 ? 30 : 230;
					}
				}

				Json out = Json::MakeObject();
				out["track"] = std::string(track.GetTheme().Name);
				out["lowest"] = static_cast<double>(lo);
				out["highest"] = static_cast<double>(hi);
				out["metres_per_pixel"] = static_cast<double>(metres);
				out["cliff_pixels"] = cliffs;
				out["steepest_off_road"] = static_cast<double>(steepest);
				AttachImage(out, image, StringArg(args, "save"));
				return out;
			} });

		server.Register({ "racing_validate", "Generates all 10 tracks and checks each against the course rules: corners, grades, landings, shortcuts, roads through each other, land over the road, and anything floating or standing in the lanes.",
			Schema({}),
			[](const Json&)
			{
				Json out = Json::MakeArray();

				for (int i = 0; i < CourseCount; ++i)
				{
					Json stats = TrackStats(i, true);
					Json warnings = Json::MakeArray();

					// The same rules as the audit and the tests.
					CourseReport report = AuditCourse(CachedTrack(i));
					{
						TrackScenery land;
						land.Inspect(CachedTrack(i));
						AuditScenery(CachedTrack(i), land, report);
					}

					for (const std::string& problem : report.Problems)
					{
						warnings.Push(problem);
					}

					Json row = Json::MakeObject();
					row["track"] = stats["name"];
					row["lengthMetres"] = stats["lengthMetres"];
					row["idealLapSeconds"] = stats["idealLapSeconds"];
					row["shortcuts"] = static_cast<int>(stats["shortcuts"].Size());
					row["generateSeconds"] = stats["generateSeconds"];
					{
						// Junction gaps that opened onto nothing get their barrier back; any open
						// edge left without one is a hole cars can leave the course through.
						const Track& built = CachedTrack(i, nullptr);
						int open = 0;

						for (int p = 0; p < built.GetPathCount(); ++p)
						{
							const auto& samples = built.GetPath(p).Samples;

							for (std::size_t k = 0; k < samples.size(); ++k)
							{
								for (const float side : { -1.0f, 1.0f })
								{
									if ((samples[k].Flags & (side > 0.0f ? TrackNoWallRight : TrackNoWallLeft)) && built.OpenEdge(p, static_cast<int>(k), side))
									{
										++open;
									}
								}
							}
						}

						row["restoredWalls"] = built.GetRestoredWalls();
						row["openEdges"] = open;

						if (open > 0)
						{
							warnings.Push(std::to_string(open) + " open edge(s) with no barrier");
						}
					}
					row["warnings"] = warnings;
					out.Push(row);
				}

				Json result = Json::MakeObject();
				result["tracks"] = out;
				return result;
			} });

		server.Register({ "racing_car",
			"Renders a car body from four sides (front 3/4, rear 3/4, side, top) with its grimy palette, plus mesh stats and tuning. Pick by car "
			"type (car 0-9) or body style (style: Hatch, Coupe, Muscle, Super, HotRod, Monster, Pickup, Rally, GrandTourer, Interceptor, Sedan, Van, "
			"Bus, Truck, Taxi). wreck shows the crumpled body; paint picks one of the 12 paints.",
			Schema({ { "car", Prop("integer", "Car type 0-9") }, { "style", Prop("string", "Body style name (overrides car)") },
				{ "paint", Prop("integer", "Paint 0-11 (default: the car's own)") }, { "wreck", Prop("boolean", "The crumpled body") },
				{ "wheels", Prop("boolean", "Bake the wheels in (default true)") }, { "size", Prop("integer", "Cell size in pixels (default 360)") },
				{ "save", Prop("string", "Also write the PNG here") } }),
			[](const Json& args)
			{
				const BodyStyle style = ParseStyle(args);
				const int car = IntArg(args, "car", 0);
				glm::vec3 paint = StringArg(args, "style").empty() ? GetCarType(car).Paint : glm::vec3(0.8f, 0.12f, 0.08f);

				if (const Json* p = args.Find("paint"))
				{
					paint = GetPaint(std::clamp(static_cast<int>(p->AsNumber()), 0, PaintCount - 1));
				}

				FlatMesh body = BuildCarBody(style, BoolArg(args, "wheels", true));

				if (BoolArg(args, "wreck", false))
				{
					body = CrumpleBody(body, style, 7u);
				}

				const PaletteImages palette = MakeCarPalette(paint, StripeOf(paint), false);
				Json out = Json::MakeObject();
				out["style"] = StyleName(style);
				out["mesh"] = MeshStats(body);
				out["collisionHalfExtents"] = Vec(BodyHalfExtents(style));
				out["clearance"] = BodyClearance(style);
				Json wheels = Json::MakeArray();

				for (const glm::vec3& w : WheelPositions(style))
				{
					wheels.Push(Vec(w));
				}

				out["wheels"] = wheels;

				if (StringArg(args, "style").empty())
				{
					out["carType"] = CarStatsJson(car);
				}

				AttachImage(out, FourViews(body, &palette, std::clamp(IntArg(args, "size", 360), 128, 1024)), StringArg(args, "save"));
				return out;
			} });

		server.Register({ "racing_mesh",
			"Inspects one procedural mesh: kind body | wreck | wheel | wheel_rear | debris | trophy, or an actor of the "
			"stunt jumps: shark | airliner | biplane | tentacle | commuter | lorry | tanker | railcar (style for car parts, index for debris 0-5 and "
			"trophy 0-2). Returns triangles, bounds, surface area, degenerate faces, open edges and swatches used, with four shaded views.",
			Schema({ { "kind", Prop("string", "body, wreck, wheel, wheel_rear, debris, trophy, shark, airliner, biplane, tentacle, commuter, lorry, tanker or railcar") }, { "style", Prop("string", "Body style name") },
				{ "car", Prop("integer", "Car type 0-9 (instead of style)") }, { "index", Prop("integer", "Debris or trophy index") },
				{ "save", Prop("string", "Also write the PNG here") } }),
			[](const Json& args)
			{
				const std::string kind = StringArg(args, "kind").empty() ? "body" : StringArg(args, "kind");
				const int index = IntArg(args, "index", 0);
				FlatMesh mesh;
				glm::vec3 paint(0.8f, 0.12f, 0.08f);

				if (kind == "body" || kind == "wreck")
				{
					const BodyStyle style = ParseStyle(args);
					mesh = BuildCarBody(style, false);

					if (kind == "wreck")
					{
						mesh = CrumpleBody(mesh, style, 7u);
					}
				}
				else if (kind == "wheel" || kind == "wheel_rear")
				{
					mesh = BuildWheel(ParseStyle(args), kind == "wheel_rear");
				}
				else if (kind == "debris")
				{
					mesh = BuildDebrisPanel(index);
				}
				else if (kind == "trophy")
				{
					mesh = BuildTrophy(std::clamp(index, 0, 2) == 0 ? SwGold : (index == 1 ? SwSilver : SwBronze));
				}
				else if (mesh = SetPieceModel(kind.c_str()); mesh.TriangleCount() == 0)
				{
					throw ToolError("Unknown kind '" + kind + "'");
				}

				const bool piece = SetPieceModel(kind.c_str()).TriangleCount() > 0;
				const PaletteImages palette = piece ? MakeEnvPalette(GetTrackTheme(0)) : MakeCarPalette(paint, StripeOf(paint), false);
				Json out = Json::MakeObject();
				out["kind"] = kind;
				out["mesh"] = MeshStats(mesh);
				AttachImage(out, FourViews(mesh, &palette, std::clamp(IntArg(args, "size", 320), 128, 1024)), StringArg(args, "save"));
				return out;
			} });

		server.Register({ "racing_capture",
			"Runs the real game and screenshots it: starts an event (or a scene), captures frames at the given wall-clock seconds "
			"after launch (the race intro takes ~5 s and the countdown 3 s), quits, and returns the frames as PNGs. Use it to check the "
			"look, the lighting and the UI at any moment.",
			Schema({ { "track", Prop("integer", "Track 0-9 (default 0)") }, { "mode", Prop("string", "race | roadrage | eliminator (default race)") },
				{ "scene", Prop("string", "race (default), menu, loading or podium: those load that scene instead of an event") },
				{ "times", Prop("array", "Seconds after launch to capture at (default [6, 12, 20])") },
				{ "autopilot", Prop("boolean", "The player's car drives itself (default true)") },
				{ "opponents", Prop("integer", "CPU cars 1-7 (default 5)") }, { "width", Prop("integer", "Window width (default 1280)") },
				{ "height", Prop("integer", "Window height (default 720)") }, { "display", Prop("integer", "Monitor index (default 2: off the main monitor)") },
				{ "commands", Prop("array", "Extra console lines to run at launch (e.g. \"racing_log 1\")") },
				{ "save_dir", Prop("string", "Keep the PNGs in this folder (default: a temp folder)") } }),
			[](const Json& args)
			{
				const int track = std::clamp(IntArg(args, "track", 0), 0, CourseCount - 1);
				std::string mode = StringArg(args, "mode");
				mode = mode.empty() ? "race" : mode;
				const std::string scene = StringArg(args, "scene");
				std::vector<double> times;

				if (const Json* list = args.Find("times"); list && list->IsArray())
				{
					for (std::size_t i = 0; i < list->Size(); ++i)
					{
						times.push_back(std::clamp((*list)[i].AsNumber(0.0), 0.5, 600.0));
					}
				}

				if (times.empty())
				{
					times = { 6.0, 12.0, 20.0 };
				}

				std::sort(times.begin(), times.end());
				std::filesystem::path folder;
				const std::string saveDir = StringArg(args, "save_dir");

				if (!saveDir.empty())
				{
					folder = std::filesystem::path(std::u8string(saveDir.begin(), saveDir.end()));
				}
				else
				{
					folder = std::filesystem::temp_directory_path() / "takedown-rush-captures" /
						std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
				}

				std::error_code ignored;
				std::filesystem::create_directories(folder, ignored);
				std::vector<std::string> arguments = { "--display", std::to_string(IntArg(args, "display", 2)), "--no-activate", "--width",
					std::to_string(std::clamp(IntArg(args, "width", 1280), 320, 3840)), "--height", std::to_string(std::clamp(IntArg(args, "height", 720), 240, 2160)),
					"--audio", "null" };

				if (const Json* extra = args.Find("commands"); extra && extra->IsArray())
				{
					for (std::size_t i = 0; i < extra->Size(); ++i)
					{
						arguments.push_back("--exec");
						arguments.push_back((*extra)[i].AsString(std::string_view{}));
					}
				}

				arguments.push_back("--exec");

				if (scene == "menu")
				{
					arguments.push_back("load RacingMenu");
				}
				else if (scene == "loading")
				{
					arguments.push_back("load RacingRace");
				}
				else if (scene == "podium")
				{
					arguments.push_back("load RacingPodium");
				}
				else
				{
					arguments.push_back("racing_race " + std::to_string(track) + " " + mode + " " + (BoolArg(args, "autopilot", true) ? "1" : "0") + " " +
						std::to_string(std::clamp(IntArg(args, "opponents", 5), 1, 7)));
				}

				std::vector<std::filesystem::path> shots;

				for (std::size_t i = 0; i < times.size(); ++i)
				{
					char name[64];
					std::snprintf(name, sizeof(name), "shot_%02zu_%.1fs.ppm", i, times[i]);
					shots.push_back(folder / name);
					std::string target = shots.back().generic_string();
					arguments.push_back("--exec");
					arguments.push_back("after.seconds " + std::to_string(times[i]) + " capture " + target);
				}

				arguments.push_back("--exec");
				arguments.push_back("after.seconds " + std::to_string(times.back() + 1.5) + " quit");
				std::string error;
				RunGame(arguments, times.back() + 60.0, error);
				std::vector<Swim::Tooling::Image> images;
				Json files = Json::MakeArray();
				Json content = Json::MakeArray();

				for (std::size_t i = 0; i < shots.size(); ++i)
				{
					Swim::Tooling::Image image;

					if (!ReadPpm(shots[i], image))
					{
						files.Push("missing: " + shots[i].filename().string());
						continue;
					}

					std::filesystem::path png = shots[i];
					png.replace_extension(".png");
					Swim::Tooling::WritePng(png, image);
					std::filesystem::remove(shots[i], ignored);
					files.Push(png.string());
					content.Push(Swim::Tooling::ImageContent(Swim::Tooling::EncodePng(image)));
				}

				Json out = Json::MakeObject();
				out["folder"] = folder.string();
				out["frames"] = files;

				if (!error.empty())
				{
					out["warning"] = error;
				}

				out["$content"] = content;
				return out;
			} });

		server.Register({ "racing_palette", "Returns the car palette atlas (colour, surface and emissive) for a paint, to check swatches and grime.",
			Schema({ { "paint", Prop("integer", "Paint 0-11") }, { "brake", Prop("boolean", "Brake lights lit") },
				{ "save", Prop("string", "Also write the PNG here") } }),
			[](const Json& args)
			{
				const int paintIndex = std::clamp(IntArg(args, "paint", 0), 0, PaintCount - 1);
				const glm::vec3 paint = GetPaint(paintIndex);
				const PaletteImages palette = MakeCarPalette(paint, StripeOf(paint), BoolArg(args, "brake", false));
				std::vector<Swim::Tooling::Image> images;

				for (const TextureImage* t : { &palette.Color, &palette.Surface, &palette.Emissive })
				{
					Swim::Tooling::Image image;
					image.Width = static_cast<std::uint32_t>(t->Width);
					image.Height = static_cast<std::uint32_t>(t->Height);
					image.Rgba = t->Pixels;
					images.push_back(std::move(image));
				}

				Json out = Json::MakeObject();
				out["paint"] = PaintName(paintIndex);
				out["layout"] = "colour | surface (g roughness, b metal) | emissive";
				AttachImage(out, Swim::Tooling::TileImages(images, 512, 512, 3), StringArg(args, "save"));
				return out;
			} });
	}

	// "audit [folder] [track...]": every rule of CourseAudit.h, and a map of each course with its
	// corners marked (their places in corners.txt).
	int RunAudit(const std::vector<std::string>& args)
	{
		const std::filesystem::path folder = args.empty() ? std::filesystem::path() : std::filesystem::path(args[0]);
		std::vector<int> which;

		for (std::size_t i = 1; i < args.size(); ++i)
		{
			which.push_back(std::atoi(args[i].c_str()));
		}

		int wrong = 0;
		std::string places;

		for (int i = 0; i < CourseCount; ++i)
		{
			if (!which.empty() && std::find(which.begin(), which.end(), i) == which.end())
			{
				continue;
			}

			const Track& track = CachedTrack(i);
			CourseReport report = AuditCourse(track);
			{
				TrackScenery land;
				land.Inspect(track);
				AuditScenery(track, land, report);
			}
			std::printf("%d %-22s lap %.0f m, straight %.0f, tightest %.0f, grade %.1f %%, landing %.0f, shortcuts save", i, track.GetTheme().Name, report.Length,
				report.LongestStraight, report.TightestRadius, report.SteepestGrade, report.ShortestLanding);

			for (const float saving : report.ShortcutSaving)
			{
				std::printf(" %.0f", saving);
			}

			std::printf("\n");

			// Where the jumps are: what a course file needs to put a gorge or a railway under one.
			for (const CourseJump& jump : track.GetDesign().Jumps)
			{
				const float at = track.AlongCorner(jump.At);
				const TrackFrame lip = track.Sample(0, at);
				std::printf("  jump %.2f at %.0f m: (%.0f, %.0f) height %.1f, heading (%.2f, %.2f), %s\n", jump.At, at, lip.Position.x, lip.Position.z, lip.Position.y,
					lip.Forward.x, lip.Forward.z, jump.Gap > 0.0f ? jump.Piece.c_str() : "no gap");
			}

			for (const std::string& problem : report.Problems)
			{
				std::printf("    %s\n", problem.c_str());
				++wrong;
			}

			if (!folder.empty())
			{
				TrackMapOptions options;
				options.Size = 900;
				options.RacingLine = true;
				const TrackImage map = RenderTrackMap(track, options);
				Swim::Tooling::Image image;
				image.Width = static_cast<std::uint32_t>(map.Width);
				image.Height = static_cast<std::uint32_t>(map.Height);
				image.Rgba = map.Rgba;
				Swim::Tooling::WritePng(folder / ("map" + std::to_string(i) + ".png"), image);
				const TrackMapTransform to = MakeTrackMapTransform(track, options.Size);

				for (std::size_t k = 0; k < track.GetDesign().Corners.size(); ++k)
				{
					const glm::vec2 at = to.ToPixel({ track.GetDesign().Corners[k].At.x, 0.0f, track.GetDesign().Corners[k].At.y });
					places += std::to_string(i) + " " + std::to_string(k) + " " + std::to_string(at.x) + " " + std::to_string(at.y) + "\n";
				}
			}
		}

		if (!folder.empty())
		{
			std::ofstream(folder / "corners.txt") << places;
		}

		return wrong ? 1 : 0;
	}

	// Every car, whole and wrecked: faces of two colours in one plane (they flicker).
	int RunFlicker()
	{
		static const char* const Names[] = { "hatch", "coupe", "muscle", "super", "hot rod", "monster", "pickup", "rally", "grand tourer", "interceptor", "sedan", "van", "bus", "truck", "taxi" };
		int wrong = 0;

		for (int i = 0; i < static_cast<int>(BodyStyle::Count); ++i)
		{
			const auto style = static_cast<BodyStyle>(i);
			const FlatMesh body = BuildCarBody(style, true);
			const auto fights = FindZFights(body);
			std::printf("%-13s %6zu triangles, %zu places\n", Names[i], body.TriangleCount(), fights.size());

			for (const ZFight& f : fights)
			{
				std::printf("    colours %d and %d over %.1f cm2, %.2f mm apart, at %.2f %.2f %.2f\n", f.SwatchA, f.SwatchB, f.Area * 10000.0f, f.Gap * 1000.0f, f.At.x, f.At.y, f.At.z);
				++wrong;
			}
		}

		return wrong ? 1 : 0;
	}

} // namespace

// The tool has no console to set it from.
int Game::Racing::RaceLogLevel() { return 0; }

int main(int argc, char** argv)
{
	if (argc > 1 && std::string(argv[1]) == "audit")
	{
		return RunAudit(std::vector<std::string>(argv + 2, argv + argc));
	}

	// Lines for a course file: places for its billboards and takedown spots.
	if (argc > 2 && std::string(argv[1]) == "extras")
	{
		Track track;
		track.Generate(GetCourse(std::atoi(argv[2])));
		std::printf("%s", SuggestExtras(track).c_str());
		return 0;
	}

	// models <folder> <name>...: pictures of the jumps' actors.
	if (argc > 3 && std::string(argv[1]) == "models")
	{
		const PaletteImages palette = MakeEnvPalette(GetTrackTheme(0));

		for (int k = 3; k < argc; ++k)
		{
			const FlatMesh mesh = SetPieceModel(argv[k]);
			std::printf("%s: %zu triangles\n", argv[k], mesh.TriangleCount());
			Json out = Json::MakeObject();
			AttachImage(out, FourViews(mesh, &palette, 760), std::string(argv[2]) + "/" + argv[k] + ".png");
		}

		return 0;
	}

	if (argc > 1 && std::string(argv[1]) == "flicker")
	{
		return RunFlicker();
	}

	Swim::Tooling::ToolServerInfo info;
	info.Name = "takedown-rush-tools";
	info.Instructions = "Inspect Takedown Rush's procedural tracks, cars and meshes. Start with racing_list, then racing_track or racing_car.";
	Swim::Tooling::ToolServer server(info);
	RegisterTools(server);
	Swim::Tooling::StdioToolTransport transport;
	transport.Start(server);

	while (transport.IsRunning())
	{
		if (server.Pump() == 0)
		{
			std::this_thread::sleep_for(std::chrono::milliseconds(4));
		}
	}

	return 0;
}
