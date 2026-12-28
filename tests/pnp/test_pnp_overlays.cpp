// PNP fork (PnpModularFrontendMap ticket 12): preview-ir 1.0.0 3D overlay
// parsing, multi-bucket mesh building, and layer/bucket visibility tests.

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <string>

#include "slic3r/GUI/PnpSupportPreview.hpp"

using namespace Slic3r;
using namespace Slic3r::GUI;

namespace {

// Two named buckets across two layers: a filled polygon at z=0.2, a filled
// polygon at z=0.4, one polyline, one marker, one diagnostic volume.
std::string preview_ir_doc()
{
    return R"({
      "preview_ir_version": "1.0.0",
      "custom_roles": [
        {"id": "com.example.dragon", "label": "Dragon infill", "rgb": "#112233", "owner_module": "com.example"}
      ],
      "layers": [],
      "overlays": [
        {
          "name": "infill-regions",
          "owner_module": "com.example",
          "rgb": [17, 34, 51],
          "polygons": [
            {"coordinates": [0,0,0.2, 10,0,0.2, 10,10,0.2, 0,10,0.2], "holes": []},
            {"coordinates": [0,0,0.4, 5,0,0.4, 5,5,0.4, 0,5,0.4], "holes": []}
          ],
          "polylines": [
            {"coordinates": [10,0,0.2, 20,0,0.2], "width_mm": 0.5}
          ],
          "markers": [
            {"position": [2,2,0.2], "kind": "seam", "label": "seam-0"}
          ]
        },
        {
          "name": "diagnostic-volumes",
          "owner_module": "host",
          "rgb": [200, 50, 50],
          "volumes": [
            {"min": [0,0,0.2], "max": [4,4,0.8], "label": "support-zone"}
          ]
        }
      ]
    })";
}

} // namespace

TEST_CASE("preview-ir 1.0.0 overlay parsing", "[pnp][overlays]")
{
    SECTION("multiple named buckets parse with colors, owners and geometry")
    {
        const PnpSupportPreviewParse parsed = parse_preview_ir(preview_ir_doc());
        REQUIRE(parsed.ok);
        REQUIRE(parsed.doc.preview_ir_version == "1.0.0");
        REQUIRE(parsed.doc.units == "mm");
        REQUIRE(parsed.doc.custom_role_ids.size() == 1);
        REQUIRE(parsed.doc.custom_role_ids[0] == "com.example.dragon");
        REQUIRE(parsed.doc.overlays.size() == 2);
        const PnpOverlayBucket& a = parsed.doc.overlays[0];
        REQUIRE(a.name == "infill-regions");
        REQUIRE(a.owner_module == "com.example");
        REQUIRE(a.rgb == std::array<uint8_t, 3>{ 17, 34, 51 });
        REQUIRE(a.polygons.size() == 2);
        REQUIRE(a.polygons[0].outer.size() == 4);
        REQUIRE_THAT(a.polygons[0].outer[0].z, Catch::Matchers::WithinAbs(0.2, 1e-9));
        REQUIRE(a.polylines.size() == 1);
        REQUIRE_THAT(a.polylines[0].width_mm, Catch::Matchers::WithinAbs(0.5, 1e-9));
        REQUIRE(a.markers.size() == 1);
        REQUIRE(a.markers[0].kind == "seam");
        REQUIRE(a.markers[0].label == "seam-0");
        REQUIRE_THAT(a.markers[0].position.x, Catch::Matchers::WithinAbs(2.0, 1e-9));
        const PnpOverlayBucket& b = parsed.doc.overlays[1];
        REQUIRE(b.name == "diagnostic-volumes");
        REQUIRE(b.volumes.size() == 1);
        REQUIRE_THAT(b.volumes[0].max.z, Catch::Matchers::WithinAbs(0.8, 1e-9));
        REQUIRE(parsed.doc.overlay_element_count() == 5);
    }

    SECTION("parse_support_preview also accepts preview-ir documents")
    {
        const PnpSupportPreviewParse parsed = parse_support_preview(preview_ir_doc());
        REQUIRE(parsed.ok);
        REQUIRE(parsed.doc.preview_ir_version == "1.0.0");
        REQUIRE(parsed.doc.overlays.size() == 2);
    }

    SECTION("unsupported preview-ir major is refused")
    {
        std::string doc = preview_ir_doc();
        doc.replace(doc.find("1.0.0"), 5, "2.0.0");
        const PnpSupportPreviewParse parsed = parse_preview_ir(doc);
        REQUIRE_FALSE(parsed.ok);
        REQUIRE(parsed.error.find("schema major 2") != std::string::npos);
    }
}

TEST_CASE("preview-ir overlay mesh building and visibility toggles", "[pnp][overlays]")
{
    const PnpSupportPreviewParse parsed = parse_preview_ir(preview_ir_doc());
    REQUIRE(parsed.ok);

    SECTION("each bucket builds its own colored mesh")
    {
        const PnpOverlayBuildOptions options;
        const auto buckets = build_overlay_mesh_buckets(parsed.doc, options);
        REQUIRE(buckets.size() == 2);
        REQUIRE(buckets[0].name == "infill-regions");
        REQUIRE(buckets[0].rgb == std::array<uint8_t, 3>{ 17, 34, 51 });
        REQUIRE_FALSE(buckets[0].mesh.empty());
        REQUIRE(buckets[0].mesh.facets_count() > 12);
        const BoundingBoxf3 bb = buckets[0].mesh.bounding_box();
        REQUIRE_THAT(bb.min.x(), Catch::Matchers::WithinAbs(0.0, 1e-3));
        REQUIRE_THAT(bb.max.x(), Catch::Matchers::WithinAbs(20.0, 1e-3));
        REQUIRE_THAT(bb.max.z(), Catch::Matchers::WithinAbs(0.5, 1e-3));
        REQUIRE(buckets[1].name == "diagnostic-volumes");
        REQUIRE(buckets[1].rgb == std::array<uint8_t, 3>{ 200, 50, 50 });
        REQUIRE_FALSE(buckets[1].mesh.empty());
        const BoundingBoxf3 vb = buckets[1].mesh.bounding_box();
        REQUIRE_THAT(vb.min.z(), Catch::Matchers::WithinAbs(0.2, 1e-3));
        REQUIRE_THAT(vb.max.z(), Catch::Matchers::WithinAbs(0.8, 1e-3));
    }

    SECTION("per-layer z filter keeps only that layer's geometry")
    {
        PnpOverlayBuildOptions options;
        options.z_min_mm = 0.15;
        options.z_max_mm = 0.25;
        const auto buckets = build_overlay_mesh_buckets(parsed.doc, options);
        REQUIRE(buckets.size() == 2);
        // infill-regions: only the 10x10 @ z=0.2 polygon + 10mm polyline +
        // marker, not the 5x5 @ z=0.4 polygon.
        REQUIRE_FALSE(buckets[0].mesh.empty());
        const BoundingBoxf3 bb = buckets[0].mesh.bounding_box();
        REQUIRE_THAT(bb.max.z(), Catch::Matchers::WithinAbs(0.45, 1e-3));
        REQUIRE_THAT(bb.max.x(), Catch::Matchers::WithinAbs(20.0, 1e-3));

        PnpOverlayBuildOptions upper;
        upper.z_min_mm = 0.35;
        upper.z_max_mm = 0.45;
        const auto upper_buckets = build_overlay_mesh_buckets(parsed.doc, upper);
        // Both buckets intersect the upper band: infill-regions via its z=0.4
        // polygon, diagnostic-volumes since its volume spans 0.2..0.8.
        REQUIRE(upper_buckets.size() == 2);
        REQUIRE(upper_buckets[0].name == "infill-regions");
        const BoundingBoxf3 ubb = upper_buckets[0].mesh.bounding_box();
        REQUIRE_THAT(ubb.max.x(), Catch::Matchers::WithinAbs(5.0, 1e-3));
        REQUIRE_THAT(ubb.min.z(), Catch::Matchers::WithinAbs(0.3, 1e-3));
    }

    SECTION("hidden buckets are skipped")
    {
        PnpOverlayBuildOptions options;
        options.hidden_buckets.insert("infill-regions");
        const auto buckets = build_overlay_mesh_buckets(parsed.doc, options);
        REQUIRE(buckets.size() == 1);
        REQUIRE(buckets[0].name == "diagnostic-volumes");

        PnpOverlayBuildOptions hide_volumes;
        hide_volumes.hidden_buckets.insert("diagnostic-volumes");
        const auto only_polys = build_overlay_mesh_buckets(parsed.doc, hide_volumes);
        REQUIRE(only_polys.size() == 1);
        REQUIRE(only_polys[0].name == "infill-regions");
    }

    SECTION("support preview meshes carry generalized overlay buckets")
    {
        const std::string doc = R"({
          "preview_ir_version": "1.0.0",
          "overlays": [
            {"name": "debug", "owner_module": "host", "rgb": [10,20,30],
             "polygons": [{"coordinates": [0,0,0.2, 2,0,0.2, 2,2,0.2, 0,2,0.2], "holes": []}]}
          ]
        })";
        const PnpSupportPreviewParse p = parse_support_preview(doc);
        REQUIRE(p.ok);
        const PnpSupportPreviewMeshes meshes = build_support_preview_meshes(p.doc, 0.2);
        REQUIRE(meshes.empty() == false);
        REQUIRE(meshes.buckets.size() == 1);
        REQUIRE(meshes.buckets[0].name == "debug");
        REQUIRE(meshes.buckets[0].rgb == std::array<uint8_t, 3>{ 10, 20, 30 });
        REQUIRE_FALSE(meshes.buckets[0].mesh.empty());
    }
}
