// PNP fork: support-preview / preview-ir document parsing and mesh building
// (see header).
//
// Deliberately free of GUI, process and backend types so tests/pnp can compile
// it into a GUI-free binary; the runner that spawns pnp_cli lives in
// PnpSupportPreview.cpp.

#include "PnpSupportPreview.hpp"

#include "libslic3r/Tesselate.hpp"
#include "libslic3r/libslic3r.h"

#include <algorithm>
#include <cmath>

#include <boost/filesystem.hpp>
#include <boost/log/trivial.hpp>
#include <nlohmann/json.hpp>

using json = nlohmann::json;

namespace Slic3r { namespace GUI {

size_t PnpSupportPreviewDoc::expolygon_count() const
{
	size_t count = 0;
	for (const PnpSupportPreviewLayer &layer : this->layers) {
		count += layer.support.size();
		count += layer.support_interface.size();
	}
	return count;
}

size_t PnpSupportPreviewDoc::overlay_element_count() const
{
	size_t count = 0;
	for (const PnpOverlayBucket &bucket : this->overlays)
		count += bucket.element_count();
	return count;
}

namespace {

// Read the leading integer of a semver string. Returns -1 when absent or
// unparseable, which the caller reports as an incompatible document rather
// than silently accepting.
int semver_major(const std::string &version)
{
	size_t i = 0;
	while (i < version.size() && version[i] >= '0' && version[i] <= '9')
		++i;
	if (i == 0)
		return -1;
	try {
		return std::stoi(version.substr(0, i));
	} catch (const std::exception &) {
		return -1;
	}
}

// pnp emits rings as [[x, y], ...] in millimetres; Orca polygons are in
// scaled integer coordinates.
bool ring_from_json(const json &node, Polygon &out)
{
	if (!node.is_array())
		return false;
	out.points.clear();
	out.points.reserve(node.size());
	for (const json &pt : node) {
		if (!pt.is_array() || pt.size() < 2 || !pt[0].is_number() || !pt[1].is_number())
			return false;
		out.points.emplace_back(scale_(pt[0].get<double>()), scale_(pt[1].get<double>()));
	}
	// A ring with fewer than three points encloses no area; drop it rather
	// than feed a degenerate contour to the tesselator.
	return out.points.size() >= 3;
}

// Parse a wire polygon array (contour + holes, millimetres) into Orca
// expolygons. Malformed entries are dropped, never fatal.
void expolygons_from_json(const json &node, ExPolygons &out)
{
	if (!node.is_array())
		return;
	for (const json &poly_node : node) {
		if (!poly_node.is_object())
			continue;
		ExPolygon ex;
		const auto contour_it = poly_node.find("contour");
		if (contour_it == poly_node.end() || !ring_from_json(*contour_it, ex.contour))
			continue;
		if (const auto holes_it = poly_node.find("holes");
		    holes_it != poly_node.end() && holes_it->is_array()) {
			for (const json &hole_node : *holes_it) {
				Polygon hole;
				if (ring_from_json(hole_node, hole))
					ex.holes.push_back(std::move(hole));
			}
		}
		// The tesselator relies on Orca's orientation convention;
		// pnp makes no promise about ring winding.
		ex.contour.make_counter_clockwise();
		for (Polygon &hole : ex.holes)
			hole.make_clockwise();
		out.push_back(std::move(ex));
	}
}

// Weld one layer's expolygons into a prism spanning `z_bottom..z_top` and
// append it to `its`. Shared by the body and interface buckets.
void append_layer_prism(indexed_triangle_set &its, const ExPolygons &expolygons,
                        double z_bottom, double z_top)
{
	if (expolygons.empty())
		return;

	// Caps: the tesselator returns loose triangles as vertex triples.
	const std::vector<Vec3d> top    = triangulate_expolygons_3d(expolygons, z_top, false);
	const std::vector<Vec3d> bottom = triangulate_expolygons_3d(expolygons, z_bottom, true);
	for (const std::vector<Vec3d> *cap : {&top, &bottom}) {
		for (size_t v = 0; v + 2 < cap->size(); v += 3) {
			const int base = int(its.vertices.size());
			its.vertices.emplace_back((*cap)[v].cast<float>());
			its.vertices.emplace_back((*cap)[v + 1].cast<float>());
			its.vertices.emplace_back((*cap)[v + 2].cast<float>());
			its.indices.emplace_back(base, base + 1, base + 2);
		}
	}

	// Side walls: one quad per ring edge, split into two triangles.
	for (const ExPolygon &ex : expolygons) {
		std::vector<const Polygon *> rings { &ex.contour };
		for (const Polygon &hole : ex.holes)
			rings.push_back(&hole);
		for (const Polygon *ring : rings) {
			const Points &pts = ring->points;
			for (size_t p = 0; p < pts.size(); ++p) {
				const Point &a = pts[p];
				const Point &b = pts[(p + 1) % pts.size()];
				const auto   ax = float(unscale<double>(a.x()));
				const auto   ay = float(unscale<double>(a.y()));
				const auto   bx = float(unscale<double>(b.x()));
				const auto   by = float(unscale<double>(b.y()));
				const int    base = int(its.vertices.size());
				its.vertices.emplace_back(ax, ay, float(z_bottom));
				its.vertices.emplace_back(bx, by, float(z_bottom));
				its.vertices.emplace_back(bx, by, float(z_top));
				its.vertices.emplace_back(ax, ay, float(z_top));
				its.indices.emplace_back(base, base + 1, base + 2);
				its.indices.emplace_back(base, base + 2, base + 3);
			}
		}
	}
}

// Append an axis-aligned box as 12 outward-facing triangles.
void append_box(indexed_triangle_set &its, double minx, double miny, double minz,
                double maxx, double maxy, double maxz)
{
	if (maxx < minx) std::swap(minx, maxx);
	if (maxy < miny) std::swap(miny, maxy);
	if (maxz < minz) std::swap(minz, maxz);
	const int b = int(its.vertices.size());
	its.vertices.emplace_back(float(minx), float(miny), float(minz)); // 0
	its.vertices.emplace_back(float(maxx), float(miny), float(minz)); // 1
	its.vertices.emplace_back(float(maxx), float(maxy), float(minz)); // 2
	its.vertices.emplace_back(float(minx), float(maxy), float(minz)); // 3
	its.vertices.emplace_back(float(minx), float(miny), float(maxz)); // 4
	its.vertices.emplace_back(float(maxx), float(miny), float(maxz)); // 5
	its.vertices.emplace_back(float(maxx), float(maxy), float(maxz)); // 6
	its.vertices.emplace_back(float(minx), float(maxy), float(maxz)); // 7
	const int faces[12][3] = {
		{0, 2, 1}, {0, 3, 2}, // bottom (-z)
		{4, 5, 6}, {4, 6, 7}, // top (+z)
		{0, 1, 5}, {0, 5, 4}, // front (-y)
		{1, 2, 6}, {1, 6, 5}, // right (+x)
		{2, 3, 7}, {2, 7, 6}, // back (+y)
		{3, 0, 4}, {3, 4, 7}, // left (-x)
	};
	for (const auto &f : faces)
		its.indices.emplace_back(b + f[0], b + f[1], b + f[2]);
}

// Arbitrary hexahedron from 8 corners in the same winding order as append_box.
void append_hexahedron(indexed_triangle_set &its,
                       const PnpOverlayPoint &p0, const PnpOverlayPoint &p1,
                       const PnpOverlayPoint &p2, const PnpOverlayPoint &p3,
                       const PnpOverlayPoint &p4, const PnpOverlayPoint &p5,
                       const PnpOverlayPoint &p6, const PnpOverlayPoint &p7)
{
	const PnpOverlayPoint corners[8] = { p0, p1, p2, p3, p4, p5, p6, p7 };
	const int b = int(its.vertices.size());
	for (const PnpOverlayPoint &p : corners)
		its.vertices.emplace_back(float(p.x), float(p.y), float(p.z));
	const int faces[12][3] = {
		{0, 2, 1}, {0, 3, 2},
		{4, 5, 6}, {4, 6, 7},
		{0, 1, 5}, {0, 5, 4},
		{1, 2, 6}, {1, 6, 5},
		{2, 3, 7}, {2, 7, 6},
		{3, 0, 4}, {3, 4, 7},
	};
	for (const auto &f : faces)
		its.indices.emplace_back(b + f[0], b + f[1], b + f[2]);
}

bool parse_flat_points(const json &node, std::vector<PnpOverlayPoint> &out, size_t min_points = 3)
{
	out.clear();
	if (!node.is_array() || node.size() < min_points * 3 || (node.size() % 3) != 0)
		return false;
	for (size_t i = 0; i + 2 < node.size(); i += 3) {
		if (!node[i].is_number() || !node[i + 1].is_number() || !node[i + 2].is_number())
			return false;
		PnpOverlayPoint p;
		p.x = node[i].get<double>();
		p.y = node[i + 1].get<double>();
		p.z = node[i + 2].get<double>();
		if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z))
			return false;
		out.push_back(p);
	}
	return out.size() >= min_points;
}

bool parse_rgb_array(const json &node, std::array<uint8_t, 3> &out)
{
	if (!node.is_array() || node.size() != 3)
		return false;
	for (size_t i = 0; i < 3; ++i) {
		if (!node[i].is_number())
			return false;
		const int v = node[i].get<int>();
		out[i] = static_cast<uint8_t>(std::max(0, std::min(255, v)));
	}
	return true;
}

void parse_overlay_buckets(const json &root, std::vector<PnpOverlayBucket> &out)
{
	const auto it = root.find("overlays");
	if (it == root.end() || !it->is_array())
		return;
	for (const json &bucket_node : *it) {
		if (!bucket_node.is_object())
			continue;
		PnpOverlayBucket bucket;
		bucket.name = bucket_node.value("name", std::string("overlay"));
		bucket.owner_module = bucket_node.value("owner_module", std::string("unknown"));
		if (const auto rgb_it = bucket_node.find("rgb"); rgb_it != bucket_node.end())
			parse_rgb_array(*rgb_it, bucket.rgb);
		bucket.visible = bucket_node.value("visible", true);

		if (const auto polys = bucket_node.find("polygons"); polys != bucket_node.end() && polys->is_array()) {
			for (const json &poly_node : *polys) {
				if (!poly_node.is_object())
					continue;
				PnpOverlayPolygon poly;
				if (const auto outer = poly_node.find("coordinates"); outer == poly_node.end() ||
				    !parse_flat_points(*outer, poly.outer))
					continue;
				if (const auto holes = poly_node.find("holes"); holes != poly_node.end() && holes->is_array()) {
					for (const json &hole_node : *holes) {
						std::vector<PnpOverlayPoint> ring;
						if (parse_flat_points(hole_node, ring))
							poly.holes.push_back(std::move(ring));
					}
				}
				bucket.polygons.push_back(std::move(poly));
			}
		}
		if (const auto lines = bucket_node.find("polylines"); lines != bucket_node.end() && lines->is_array()) {
			for (const json &line_node : *lines) {
				if (!line_node.is_object())
					continue;
				PnpOverlayPolyline line;
				const auto coords = line_node.find("coordinates");
				if (coords == line_node.end() || !parse_flat_points(*coords, line.points, 2) || line.points.size() < 2)
					continue;
				line.width_mm = line_node.value("width_mm", 0.4);
				bucket.polylines.push_back(std::move(line));
			}
		}
		if (const auto markers = bucket_node.find("markers"); markers != bucket_node.end() && markers->is_array()) {
			for (const json &marker_node : *markers) {
				if (!marker_node.is_object())
					continue;
				const auto pos = marker_node.find("position");
				if (pos == marker_node.end() || !pos->is_array() || pos->size() < 3 ||
				    !(*pos)[0].is_number() || !(*pos)[1].is_number() || !(*pos)[2].is_number())
					continue;
				PnpOverlayMarker marker;
				marker.position.x = (*pos)[0].get<double>();
				marker.position.y = (*pos)[1].get<double>();
				marker.position.z = (*pos)[2].get<double>();
				marker.kind = marker_node.value("kind", std::string("marker"));
				if (const auto label = marker_node.find("label"); label != marker_node.end() && label->is_string())
					marker.label = label->get<std::string>();
				bucket.markers.push_back(std::move(marker));
			}
		}
		if (const auto volumes = bucket_node.find("volumes"); volumes != bucket_node.end() && volumes->is_array()) {
			for (const json &vol_node : *volumes) {
				if (!vol_node.is_object())
					continue;
				const auto min_it = vol_node.find("min");
				const auto max_it = vol_node.find("max");
				if (min_it == vol_node.end() || max_it == vol_node.end() ||
				    !min_it->is_array() || !max_it->is_array() ||
				    min_it->size() < 3 || max_it->size() < 3)
					continue;
				PnpOverlayVolume volume;
				volume.min.x = (*min_it)[0].get<double>();
				volume.min.y = (*min_it)[1].get<double>();
				volume.min.z = (*min_it)[2].get<double>();
				volume.max.x = (*max_it)[0].get<double>();
				volume.max.y = (*max_it)[1].get<double>();
				volume.max.z = (*max_it)[2].get<double>();
				if (const auto label = vol_node.find("label"); label != vol_node.end() && label->is_string())
					volume.label = label->get<std::string>();
				bucket.volumes.push_back(std::move(volume));
			}
		}
		out.push_back(std::move(bucket));
	}
}

void parse_preview_custom_role_ids(const json &root, std::vector<std::string> &out)
{
	const auto it = root.find("custom_roles");
	if (it == root.end() || !it->is_array())
		return;
	for (const json &role : *it) {
		if (!role.is_object())
			continue;
		if (const auto id = role.find("id"); id != role.end() && id->is_string())
			out.push_back(id->get<std::string>());
	}
}

bool point_z_in_range(double z, const PnpOverlayBuildOptions &options)
{
	return z >= options.z_min_mm && z <= options.z_max_mm;
}

bool range_intersects(double z_min, double z_max, const PnpOverlayBuildOptions &options)
{
	return z_max >= options.z_min_mm && z_min <= options.z_max_mm;
}

// Convert a preview-ir polygon ring to Orca's scaled XY polygon.
bool overlay_ring_to_polygon(const std::vector<PnpOverlayPoint> &ring, Polygon &out)
{
	if (ring.size() < 3)
		return false;
	out.points.clear();
	out.points.reserve(ring.size());
	for (const PnpOverlayPoint &p : ring)
		out.points.emplace_back(scale_(p.x), scale_(p.y));
	return out.points.size() >= 3;
}

} // anonymous namespace

PnpSupportPreviewParse parse_preview_ir(const std::string &json_text)
{
	PnpSupportPreviewParse result;
	json root = json::parse(json_text, nullptr, false);
	if (root.is_discarded()) {
		result.error = "preview-ir output is not valid JSON";
		return result;
	}
	if (!root.is_object()) {
		result.error = "preview-ir output is not a JSON object";
		return result;
	}
	result.doc.preview_ir_version = root.value("preview_ir_version", std::string());
	const int major = semver_major(result.doc.preview_ir_version);
	if (major < 0) {
		result.error = "preview-ir document has no readable preview_ir_version";
		return result;
	}
	if (major != PNP_PREVIEW_IR_SCHEMA_MAJOR) {
		result.error = "preview-ir schema major " + std::to_string(major)
		             + " is not supported by this build (expected "
		             + std::to_string(PNP_PREVIEW_IR_SCHEMA_MAJOR) + ")";
		return result;
	}
	result.doc.schema_version = result.doc.preview_ir_version;
	result.doc.units = root.value("units", std::string("mm"));
	if (result.doc.units != "mm") {
		result.error = "preview-ir units \"" + result.doc.units + "\" are not millimetres";
		return result;
	}
	parse_preview_custom_role_ids(root, result.doc.custom_role_ids);
	parse_overlay_buckets(root, result.doc.overlays);
	if (const auto layers_it = root.find("layers"); layers_it != root.end() && layers_it->is_array())
		result.doc.layer_count = static_cast<int>(layers_it->size());
	result.ok = true;
	return result;
}

PnpSupportPreviewParse parse_support_preview(const std::string &json_text)
{
	PnpSupportPreviewParse result;

	json root = json::parse(json_text, nullptr, false);
	if (root.is_discarded()) {
		result.error = "support-preview output is not valid JSON";
		return result;
	}
	if (!root.is_object()) {
		result.error = "support-preview output is not a JSON object";
		return result;
	}

	// PnpModularFrontendMap ticket 12: frontend-neutral preview-ir 1.0.0
	// documents are accepted through the same seam so overlays ride the GL
	// overlay pipeline.
	if (const auto it = root.find("preview_ir_version"); it != root.end() && it->is_string())
		return parse_preview_ir(json_text);

	result.doc.schema_version = root.value("schema_version", std::string());
	const int major           = semver_major(result.doc.schema_version);
	if (major < 0) {
		result.error = "support-preview document has no readable schema_version";
		return result;
	}
	if (major != PNP_SUPPORT_PREVIEW_SCHEMA_MAJOR) {
		result.error = "support-preview schema major " + std::to_string(major)
		             + " is not supported by this build (expected "
		             + std::to_string(PNP_SUPPORT_PREVIEW_SCHEMA_MAJOR) + ")";
		return result;
	}

	// The geometry is consumed as millimetres; a future unit change must not
	// be read as mm and silently scaled wrong.
	result.doc.units = root.value("units", std::string("mm"));
	if (result.doc.units != "mm") {
		result.error = "support-preview units \"" + result.doc.units + "\" are not millimetres";
		return result;
	}

	result.doc.layer_count = root.value("layer_count", 0);

	if (const auto it = root.find("layers"); it != root.end() && it->is_array()) {
		result.doc.layers.reserve(it->size());
		for (const json &layer_node : *it) {
			if (!layer_node.is_object())
				continue;
			PnpSupportPreviewLayer layer;
			layer.layer_index = layer_node.value("layer_index", 0);
			layer.z_mm        = layer_node.value("z_mm", 0.);

			// Schema 1.1.0 adds `support_body` — the actual support
			// structures (SupportPlanIR SupportBody role regions). Prefer it
			// over the 1.0.0 `support` field, which carries the model's own
			// cross-sections at support layers and renders as a green copy
			// of the model. An empty `support_body` is authoritative (no
			// supports); only a document without the field falls back.
			const json* support_src = nullptr;
			if (const auto body_it = layer_node.find("support_body");
			    body_it != layer_node.end() && body_it->is_array())
				support_src = &*body_it;
			else if (const auto support_it = layer_node.find("support");
			         support_it != layer_node.end() && support_it->is_array())
				support_src = &*support_it;
			if (support_src != nullptr)
				expolygons_from_json(*support_src, layer.support);

			// Schema 1.2.0 adds `support_interface` — the interface role
			// regions (where the support meets the model and the bed),
			// rendered as a distinct band. Absent in older documents.
			if (const auto interface_it = layer_node.find("support_interface");
			    interface_it != layer_node.end())
				expolygons_from_json(*interface_it, layer.support_interface);

			result.doc.layers.push_back(std::move(layer));
		}
	}

	// Tolerate an `overlays` array on a support-preview document too.
	parse_overlay_buckets(root, result.doc.overlays);

	result.ok = true;
	return result;
}

std::vector<PnpOverlayMeshBucket> build_overlay_mesh_buckets(const PnpSupportPreviewDoc &doc,
                                                             const PnpOverlayBuildOptions &options)
{
	std::vector<PnpOverlayMeshBucket> result;
	double thickness = options.fallback_layer_height_mm;
	if (!(thickness > 0.))
		thickness = 0.2;
	const double half = 0.5 * thickness;

	for (const PnpOverlayBucket &bucket : doc.overlays) {
		if (!bucket.visible || options.hidden_buckets.find(bucket.name) != options.hidden_buckets.end())
			continue;
		indexed_triangle_set its;

		for (const PnpOverlayPolygon &poly : bucket.polygons) {
			if (poly.outer.size() < 3)
				continue;
			double z_min = poly.outer[0].z, z_max = poly.outer[0].z;
			for (const PnpOverlayPoint &p : poly.outer) {
				z_min = std::min(z_min, p.z);
				z_max = std::max(z_max, p.z);
			}
			const double z_mid = 0.5 * (z_min + z_max);
			if (!point_z_in_range(z_mid, options))
				continue;
			ExPolygon ex;
			if (!overlay_ring_to_polygon(poly.outer, ex.contour))
				continue;
			for (const auto &hole_pts : poly.holes) {
				Polygon hole;
				if (overlay_ring_to_polygon(hole_pts, hole))
					ex.holes.push_back(std::move(hole));
			}
			ex.contour.make_counter_clockwise();
			for (Polygon &hole : ex.holes)
				hole.make_clockwise();
			append_layer_prism(its, ExPolygons { std::move(ex) }, z_min - half, z_max + half);
		}

		for (const PnpOverlayPolyline &line : bucket.polylines) {
			const double width = line.width_mm > 0. ? line.width_mm : 0.4;
			const double hw = 0.5 * width;
			for (size_t i = 0; i + 1 < line.points.size(); ++i) {
				const PnpOverlayPoint &a = line.points[i];
				const PnpOverlayPoint &b = line.points[i + 1];
				const double seg_z_min = std::min(a.z, b.z);
				const double seg_z_max = std::max(a.z, b.z);
				if (!range_intersects(seg_z_min, seg_z_max, options))
					continue;
				const double dx = b.x - a.x;
				const double dy = b.y - a.y;
				const double len = std::sqrt(dx * dx + dy * dy);
				if (len < 1e-9)
					continue;
				const double nx = -dy / len * hw;
				const double ny =  dx / len * hw;
				const double z0 = seg_z_min - hw;
				const double z1 = seg_z_max + hw;
				PnpOverlayPoint p0 { a.x + nx, a.y + ny, z0 };
				PnpOverlayPoint p1 { b.x + nx, b.y + ny, z0 };
				PnpOverlayPoint p2 { b.x - nx, b.y - ny, z0 };
				PnpOverlayPoint p3 { a.x - nx, a.y - ny, z0 };
				PnpOverlayPoint p4 = p0; p4.z = z1;
				PnpOverlayPoint p5 = p1; p5.z = z1;
				PnpOverlayPoint p6 = p2; p6.z = z1;
				PnpOverlayPoint p7 = p3; p7.z = z1;
				append_hexahedron(its, p0, p1, p2, p3, p4, p5, p6, p7);
			}
		}

		for (const PnpOverlayMarker &marker : bucket.markers) {
			if (!point_z_in_range(marker.position.z, options))
				continue;
			const double s = 0.2;
			append_box(its, marker.position.x - s, marker.position.y - s, marker.position.z - s,
			           marker.position.x + s, marker.position.y + s, marker.position.z + s);
		}

		for (const PnpOverlayVolume &volume : bucket.volumes) {
			const double z_min = std::min(volume.min.z, volume.max.z);
			const double z_max = std::max(volume.min.z, volume.max.z);
			if (!range_intersects(z_min, z_max, options))
				continue;
			append_box(its, volume.min.x, volume.min.y, z_min, volume.max.x, volume.max.y, z_max);
		}

		if (its.vertices.empty() || its.indices.empty())
			continue;
		PnpOverlayMeshBucket out;
		out.name = bucket.name;
		out.owner_module = bucket.owner_module;
		out.rgb = bucket.rgb;
		out.visible = true;
		out.mesh = TriangleMesh(std::move(its));
		result.push_back(std::move(out));
	}
	return result;
}

PnpSupportPreviewMeshes build_support_preview_meshes(const PnpSupportPreviewDoc &doc,
                                                     double fallback_layer_height_mm,
                                                     const PnpOverlayBuildOptions &overlay_options)
{
	if (fallback_layer_height_mm <= 0.)
		fallback_layer_height_mm = 0.2;

	indexed_triangle_set body_its;
	indexed_triangle_set interface_its;
	double               previous_z = 0.;

	for (size_t i = 0; i < doc.layers.size(); ++i) {
		const PnpSupportPreviewLayer &layer = doc.layers[i];
		// Thickness from the gap to the previous layer, so variable layer
		// height comes out right. A non-ascending z (which pnp should never
		// emit, but we do not have to trust) falls back to the nominal height.
		double thickness = (i == 0) ? layer.z_mm : layer.z_mm - previous_z;
		if (thickness <= 0.)
			thickness = fallback_layer_height_mm;
		previous_z = layer.z_mm;

		if (layer.support.empty() && layer.support_interface.empty())
			continue;

		const double z_top    = layer.z_mm;
		const double z_bottom = layer.z_mm - thickness;

		append_layer_prism(body_its, layer.support, z_bottom, z_top);
		append_layer_prism(interface_its, layer.support_interface, z_bottom, z_top);
	}

	PnpSupportPreviewMeshes meshes;
	meshes.body           = TriangleMesh(body_its);
	meshes.interface_mesh = TriangleMesh(interface_its);

	if (!body_its.vertices.empty()) {
		PnpOverlayMeshBucket bucket;
		bucket.name = "support-body";
		bucket.owner_module = "support";
		bucket.rgb = { 0, 255, 0 };
		bucket.mesh = TriangleMesh(body_its);
		meshes.buckets.push_back(std::move(bucket));
	}
	if (!interface_its.vertices.empty()) {
		PnpOverlayMeshBucket bucket;
		bucket.name = "support-interface";
		bucket.owner_module = "support";
		bucket.rgb = { 230, 128, 0 };
		bucket.mesh = TriangleMesh(interface_its);
		meshes.buckets.push_back(std::move(bucket));
	}

	PnpOverlayBuildOptions options = overlay_options;
	if (!(options.fallback_layer_height_mm > 0.))
		options.fallback_layer_height_mm = fallback_layer_height_mm;
	std::vector<PnpOverlayMeshBucket> overlay_buckets = build_overlay_mesh_buckets(doc, options);
	for (PnpOverlayMeshBucket &bucket : overlay_buckets)
		meshes.buckets.push_back(std::move(bucket));

	return meshes;
}

PnpSupportFamily pnp_support_family_from_type(const std::string &support_type)
{
	// Mirror pnp's `canonical_support_family` (crates/slicer-ir/src/slice_ir.rs):
	// `tree*`/`hybrid*` -> tree, everything else -> traditional. Orca's four
	// enum values (stNormalAuto/stTreeAuto/stNormal/stTree) all land on the
	// intended family.
	if (support_type.rfind("stTree", 0) == 0 || support_type.rfind("hybrid", 0) == 0)
		return PnpSupportFamily::Tree;
	return PnpSupportFamily::Traditional;
}

} } // namespace Slic3r::GUI
