// PNP fork: support-preview overlay for the FDM-supports gizmo.
//
// F13 deleted PrintObject::generate_support_preview() along with the native
// support pipeline and left GLGizmoFdmSupports paint-only, noting that
// restoring the overlay via a CLI geometry query was "pnp handoff item 13".
// pnp_cli grew that query (`support-preview`), so this is the fork half:
// parse its JSON document and turn the per-layer 2D slices back into a mesh
// the gizmo can render.
//
// PnpModularFrontendMap ticket 12 generalizes this document to also consume
// the frontend-neutral `preview-ir` 1.0.0 overlay buckets (multiple named
// buckets with RGB colors and 3D per-layer geometry: polygons, polylines,
// markers, volumes) and builds one render bucket per overlay.
//
// The parse/mesh half is deliberately free of GUI and process types so it can
// be unit-tested from a JSON literal; PnpSupportPreview.cpp holds the runner
// that actually spawns pnp_cli.

#ifndef slic3r_GUI_PnpSupportPreview_hpp_
#define slic3r_GUI_PnpSupportPreview_hpp_

#include <array>
#include <atomic>
#include <cstdint>
#include <set>
#include <string>
#include <vector>

#include <boost/filesystem/path.hpp>

#include "libslic3r/ExPolygon.hpp"
#include "libslic3r/TriangleMesh.hpp"

namespace Slic3r {
class DynamicPrintConfig;
}

namespace Slic3r { namespace GUI {

// pnp_cli's support-preview document version this build understands. The
// document carries a semver string; we gate on the major only, matching the
// config-schema and progress-event gates on PnpBackend.
static constexpr int PNP_SUPPORT_PREVIEW_SCHEMA_MAJOR = 1;

// preview-ir 1.0.0 (Layer 2 sidecar/IR) wire version gate.
static constexpr int PNP_PREVIEW_IR_SCHEMA_MAJOR = 1;

struct PnpSupportPreviewLayer
{
	int        layer_index = 0;
	// Top of the layer, in millimetres, as reported by pnp.
	double     z_mm        = 0.;
	// Actual support structures (schema 1.1.0 `support_body`; the 1.0.0
	// `support` field falls back when the field is absent).
	ExPolygons support;
	// Interface role regions (schema 1.2.0 `support_interface`) — where the
	// support meets the model and the bed. Rendered as a distinct band.
	ExPolygons support_interface;
};

struct PnpOverlayPoint
{
	double x = 0.;
	double y = 0.;
	double z = 0.;
};

struct PnpOverlayPolygon
{
	// Outer ring and holes, in millimetres (3D points; z is usually constant
	// per layer). Rings with fewer than three points are dropped on parse.
	std::vector<PnpOverlayPoint> outer;
	std::vector<std::vector<PnpOverlayPoint>> holes;
};

struct PnpOverlayPolyline
{
	std::vector<PnpOverlayPoint> points;
	double width_mm = 0.4;
};

struct PnpOverlayMarker
{
	PnpOverlayPoint position;
	std::string kind;
	std::string label;
};

struct PnpOverlayVolume
{
	PnpOverlayPoint min;
	PnpOverlayPoint max;
	std::string label;
};

// One named module-contributed 3D overlay bucket from preview-ir `overlays[]`.
struct PnpOverlayBucket
{
	std::string name;
	std::string owner_module;
	std::array<uint8_t, 3> rgb { 128, 128, 128 };
	bool visible = true;
	std::vector<PnpOverlayPolygon> polygons;
	std::vector<PnpOverlayPolyline> polylines;
	std::vector<PnpOverlayMarker> markers;
	std::vector<PnpOverlayVolume> volumes;

	size_t element_count() const
	{
		return polygons.size() + polylines.size() + markers.size() + volumes.size();
	}
};

struct PnpSupportPreviewDoc
{
	std::string                         schema_version;
	std::string                         preview_ir_version;
	std::string                         units;
	int                                 layer_count = 0;
	std::vector<PnpSupportPreviewLayer> layers;
	// preview-ir 1.0.0 named overlay buckets (also tolerated as `overlays`
	// inside a support-preview document).
	std::vector<PnpOverlayBucket>       overlays;
	// preview-ir 1.0.0 custom role definitions (id/label/rgb/owner).
	std::vector<std::string>            custom_role_ids;

	// Total expolygons across every layer and both buckets; 0 means "no
	// supports here", which is a legitimate result (supports disabled, or
	// nothing needs them).
	size_t expolygon_count() const;
	// Total overlay elements across every bucket.
	size_t overlay_element_count() const;
};

struct PnpSupportPreviewParse
{
	bool                 ok = false;
	// Empty when ok; a human-readable reason otherwise.
	std::string          error;
	PnpSupportPreviewDoc doc;
};

// Parse a pnp_cli support-preview document. Rejects a schema major this build
// does not know, a non-millimetre unit, and malformed JSON; tolerates missing
// optional fields so a future minor can add them. Also accepts a preview-ir
// document (detected by `preview_ir_version`) and populates `overlays`.
PnpSupportPreviewParse parse_support_preview(const std::string& json_text);

// Parse a frontend-neutral preview-ir 1.0.0 document (`preview_ir_version`),
// its named overlay buckets and custom-role table. Also accepts a legacy
// support-preview document for callers that route by file kind.
PnpSupportPreviewParse parse_preview_ir(const std::string& json_text);

// Extrude each layer's expolygons into a prism spanning that layer's
// thickness, and weld the layers into one mesh per bucket: `body` from
// `support` (the actual support structures), `interface` from
// `support_interface` (the interface band). The gizmo renders them as
// separate volumes so the band can carry its own colour.
//
// Layer thickness is taken from the gap to the previous layer's z, so variable
// layer height comes out right; the first layer falls back to its own z, and a
// non-positive gap falls back to `fallback_layer_height_mm` (a layer list that
// is not strictly ascending would otherwise produce inverted prisms).
struct PnpOverlayMeshBucket
{
	std::string       name;
	std::string       owner_module;
	std::array<uint8_t, 3> rgb { 128, 128, 128 };
	TriangleMesh      mesh;
	bool              visible = true;
};

struct PnpOverlayBuildOptions
{
	// Thickness used for preview-ir polygons / polylines / markers (and as the
	// support-preview fallback layer height).
	double fallback_layer_height_mm = 0.2;
	// Per-layer visibility filter: only geometry whose Z falls in
	// [z_min_mm, z_max_mm] is built. Defaults keep every layer.
	double z_min_mm = -1.0e30;
	double z_max_mm =  1.0e30;
	// Bucket toggles: names in this set are skipped (empty = show all).
	std::set<std::string> hidden_buckets;
};

// Build one triangle mesh per preview-ir overlay bucket, honoring bucket and
// per-layer visibility from `options`. Empty/off-range buckets are omitted.
std::vector<PnpOverlayMeshBucket> build_overlay_mesh_buckets(const PnpSupportPreviewDoc& doc,
                                                             const PnpOverlayBuildOptions& options);

struct PnpSupportPreviewMeshes
{
	TriangleMesh body;
	// Named `interface_mesh`, not `interface`: MSVC reserves `interface` (COM
	// extension keyword, active via the PCH's Windows headers).
	TriangleMesh interface_mesh;
	// Generalized overlay buckets: support body/interface plus every
	// preview-ir overlay bucket from the document, each with its own RGB color
	// and visibility flag.
	std::vector<PnpOverlayMeshBucket> buckets;

	bool empty() const
	{
		if (!body.empty() || !interface_mesh.empty())
			return false;
		for (const PnpOverlayMeshBucket& bucket : buckets)
			if (!bucket.mesh.empty())
				return false;
		return true;
	}
};

PnpSupportPreviewMeshes build_support_preview_meshes(const PnpSupportPreviewDoc& doc,
                                                     double                      fallback_layer_height_mm,
                                                     const PnpOverlayBuildOptions& overlay_options = PnpOverlayBuildOptions{});

// The support family the overlay's config selects, mirroring pnp's
// `canonical_support_family` (`tree*`/`hybrid*` -> tree, everything else ->
// traditional). The fork sends one global `support_type`, so the whole
// overlay is one family; the gizmo tints the body volume by it.
enum class PnpSupportFamily { Tree, Traditional };

PnpSupportFamily pnp_support_family_from_type(const std::string& support_type);

struct PnpSupportPreviewRun
{
	bool         ok = false;
	std::string  error;
	PnpSupportPreviewMeshes meshes;
	// Diagnostics for the log; also what the gizmo reports when the run
	// succeeds but yields nothing to draw.
	size_t layer_count     = 0;
	size_t expolygon_count = 0;
	size_t overlay_count   = 0;
};

// Run `pnp_cli support-preview` over an already-exported 3MF (the translated
// config rides in the 3MF's project_settings.config sidecar — no separate
// config file), then parse and build the mesh. Blocking: call it from a
// worker thread.
//
// `cancel` is polled while waiting; when it turns true the child is terminated
// and the result comes back not-ok with an empty error (a cancel is not a
// failure and must not raise a notification).
PnpSupportPreviewRun run_support_preview(const boost::filesystem::path& model_3mf,
                                         double                         fallback_layer_height_mm,
                                         const std::atomic<bool>&       cancel);

} } // namespace Slic3r::GUI

#endif // slic3r_GUI_PnpSupportPreview_hpp_
