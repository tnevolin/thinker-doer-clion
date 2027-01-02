Original base placement algorithm, copied on 2027-01-01 before the changes of the same day. Not compiled.

- wtp_aiMoveColony.cpp, wtp_aiMoveColony.h: the complete files.
- Main parts: getBuildSitePlacementScore, getBuildSiteOverlapScore, getBuildSiteConnectionScore, getBuildSiteLandUseScore, populateConcaveTiles, the table PLACEMENT_CONGESTION.

Settings of thinker.ini it was used with:

    ai_expansion_travel_time_scale=8.0
    ai_expansion_tile_decay=0.80
    ai_expansion_site_value_scale=0.54
    ai_expansion_coastal_base_small=0.15
    ai_expansion_coastal_base_large=0.30
    ai_expansion_ocean_connection_base=1.00
    ai_expansion_coastal_base_small_land=0.50
    ai_expansion_radius_overlap_ignored=2
    ai_expansion_radius_overlap_coefficient=-0.5
    ai_expansion_internal_border_connection_coefficient=+0.25
    ai_expansion_external_border_connection_coefficient=+0.05
    ai_expansion_land_use_coefficient=-0.30
