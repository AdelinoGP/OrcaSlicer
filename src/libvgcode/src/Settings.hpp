///|/ Copyright (c) Prusa Research 2023 Enrico Turri @enricoturri1966, Pavel Mikuš @Godrak
///|/
///|/ libvgcode is released under the terms of the AGPLv3 or higher
///|/
#ifndef VGCODE_SETTINGS_HPP
#define VGCODE_SETTINGS_HPP

#include "../include/Types.hpp"

#include <map>

namespace libvgcode {

struct Settings
{
		//
	  // Visualization parameters
		//
		EViewType view_type{ EViewType::FeatureType };
		ETimeMode time_mode{ ETimeMode::Normal };
		bool top_layer_only_view_range{ false };
		bool spiral_vase_mode{ false };
		//
		// Required update flags
		//
		bool update_view_full_range{ true };
		bool update_enabled_entities{ true };
		bool update_colors{ true };

		//
		// Visibility maps
		//
		std::array<bool, std::size_t(EOptionType::COUNT)> options_visibility{
			    false, // Travels
				false, // Wipes
				false, // Retractions
				false, // Unretractions
				true,  // Seams
				false, // ToolChanges
				false, // ColorChanges
				false, // PausePrints
				false, // CustomGCodes
#if VGCODE_ENABLE_COG_AND_TOOL_MARKERS
				false, // CenterOfGravity
				true   // ToolMarker
#endif // VGCODE_ENABLE_COG_AND_TOOL_MARKERS
		};

		// PnpModularFrontendMap ticket 12: built-in roles 0..19 plus dynamic
		// custom module role slots 20..254. The canonical toggle state lives in
		// libvgcode::ExtrusionRoleTable; this snapshot mirrors it for color-range
		// cache invalidation.
		std::array<bool, GCODE_EXTRUSION_ROLES_CAPACITY> extrusion_roles_visibility = []() {
			std::array<bool, GCODE_EXTRUSION_ROLES_CAPACITY> values { };
			values.fill(true);
			return values;
		}();
};

} // namespace libvgcode

#endif // VGCODE_SETTINGS_HPP
