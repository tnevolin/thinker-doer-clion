
#include "main.h"
#include "lib/ini.h"
#include "wtp_autoplay.h"

FILE* debug_log = NULL;
Config conf;
AIPlans plans[MaxPlayerNum];
set_str_t movedlabels;
map_str_t musiclabels;
std::string startup_load_path = "";
std::vector<std::pair<std::string,std::string>> faction_pool;
std::vector<std::pair<size_t,size_t>> faction_pair;


int option_handler(void* user, const char* section, const char* name, const char* value) {
    #define MATCH(n) strcmp(name, n) == 0
    char buf[INI_MAX_LINE];
    Config* cf = (Config*)user;
    strcpy_n(buf, INI_MAX_LINE, value);

    if (strcmp(section, "thinker") != 0 && strcmp(section, "wtp") != 0) {
        return opt_handle_error(section, name);
    } else if (MATCH("DirectDraw")) {
        cf->directdraw = atoi(value);
    } else if (MATCH("DisableOpeningMovie")) {
        cf->disable_opening_movie = atoi(value);
    } else if (MATCH("video_mode")) {
        cf->video_mode = clamp(atoi(value), 0, 2);
    } else if (MATCH("window_width")) {
        cf->window_width = atoi(value);
    } else if (MATCH("window_height")) {
        cf->window_height = atoi(value);
    } else if (MATCH("smac_only")) {
        cf->smac_only = atoi(value);
    } else if (MATCH("smooth_scrolling")) {
        cf->smooth_scrolling = atoi(value);
    } else if (MATCH("scroll_area")) {
        cf->scroll_area = max(0, atoi(value));
    } else if (MATCH("auto_minimise")) {
        cf->auto_minimise = atoi(value);
    } else if (MATCH("render_base_info")) {
        cf->render_base_info = atoi(value);
    } else if (MATCH("render_high_detail")) {
        cf->render_high_detail = atoi(value);
    } else if (MATCH("editor_free_units")) {
        cf->editor_free_units = atoi(value);
    } else if (MATCH("autosave_interval")) {
        cf->autosave_interval = atoi(value);
    } else if (MATCH("warn_on_former_replace")) {
        cf->warn_on_former_replace = atoi(value);
    } else if (MATCH("manage_player_bases")) {
        cf->manage_player_bases = atoi(value);
    } else if (MATCH("manage_player_units")) {
        cf->manage_player_units = atoi(value);
    } else if (MATCH("render_probe_labels")) {
        cf->render_probe_labels = atoi(value);
    } else if (MATCH("foreign_treaty_popup")) {
        cf->foreign_treaty_popup = atoi(value);
    } else if (MATCH("game_event_popup")) {
        cf->game_event_popup = atoi(value);
    } else if (MATCH("new_base_names")) {
        cf->new_base_names = atoi(value);
    } else if (MATCH("new_unit_names")) {
        cf->new_unit_names = atoi(value);
    } else if (MATCH("design_units")) {
        cf->design_units = atoi(value);
    } else if (MATCH("factions_enabled")) {
        cf->factions_enabled = atoi(value);
    } else if (MATCH("social_ai")) {
        cf->social_ai = atoi(value);
    } else if (MATCH("social_ai_bias")) {
        cf->social_ai_bias = clamp(atoi(value), 0, 1000);
    } else if (MATCH("tech_balance")) {
        cf->tech_balance = atoi(value);
    } else if (MATCH("base_hurry")) {
        cf->base_hurry = atoi(value);
    } else if (MATCH("base_spacing")) {
        cf->base_spacing = clamp(atoi(value), 2, 8);
    } else if (MATCH("base_nearby_limit")) {
        cf->base_nearby_limit = atoi(value);
    } else if (MATCH("expansion_limit")) {
        cf->expansion_limit = atoi(value);
    } else if (MATCH("expansion_autoscale")) {
        cf->expansion_autoscale = atoi(value);
    } else if (MATCH("limit_project_start")) {
        cf->limit_project_start = atoi(value);
    } else if (MATCH("max_satellites")) {
        cf->max_satellites = max(0, atoi(value));
    } else if (MATCH("new_world_builder")) {
        cf->new_world_builder = atoi(value);
    } else if (MATCH("world_continents")) {
        cf->world_continents = atoi(value);
    } else if (MATCH("world_polar_caps")) {
        cf->world_polar_caps = atoi(value);
    } else if (MATCH("world_hills_mod")) {
        cf->world_hills_mod = clamp(atoi(value), 0, 100);
    } else if (MATCH("world_ocean_mod")) {
        cf->world_ocean_mod = clamp(atoi(value), 0, 100);
    } else if (MATCH("world_islands_mod")) {
        cf->world_islands_mod = atoi(value);
    } else if (MATCH("world_mirror_x")) {
        cf->world_mirror_x = atoi(value);
    } else if (MATCH("world_mirror_y")) {
        cf->world_mirror_y = atoi(value);
    } else if (MATCH("modified_landmarks")) {
        cf->modified_landmarks = atoi(value);
    } else if (MATCH("world_sea_levels")) {
        opt_list_parse(cf->world_sea_levels, buf, 3, 0, 100);
    } else if (MATCH("time_warp_mod")) {
        cf->time_warp_mod = atoi(value);
    } else if (MATCH("time_warp_techs")) {
        cf->time_warp_techs = atoi(value);
    } else if (MATCH("time_warp_projects")) {
        cf->time_warp_projects = atoi(value);
    } else if (MATCH("time_warp_start_turn")) {
        cf->time_warp_start_turn = clamp(atoi(value), 0, 500);
    } else if (MATCH("spawn_free_units")) {
        opt_list_parse(cf->spawn_free_units, buf, 9, 0, 1000);
    } else if (MATCH("player_colony_pods")) {
        cf->player_colony_pods = atoi(value);
    } else if (MATCH("computer_colony_pods")) {
        cf->computer_colony_pods = atoi(value);
    } else if (MATCH("player_formers")) {
        cf->player_formers = atoi(value);
    } else if (MATCH("computer_formers")) {
        cf->computer_formers = atoi(value);
    } else if (MATCH("player_satellites")) {
        opt_list_parse(cf->player_satellites, buf, 3, 0, 1000);
    } else if (MATCH("computer_satellites")) {
        opt_list_parse(cf->computer_satellites, buf, 3, 0, 1000);
    } else if (MATCH("faction_placement")) {
        cf->faction_placement = atoi(value);
    } else if (MATCH("nutrient_bonus")) {
        cf->nutrient_bonus = atoi(value);
    } else if (MATCH("rare_supply_pods")) {
        cf->rare_supply_pods = atoi(value);
    } else if (MATCH("simple_cost_factor")) {
        cf->simple_cost_factor = atoi(value);
    } else if (MATCH("revised_tech_cost")) {
        cf->revised_tech_cost = atoi(value);
    } else if (MATCH("tech_stagnate_rate")) {
        cf->tech_stagnate_rate = max(1, atoi(value));
    } else if (MATCH("fast_fungus_movement")) {
        cf->fast_fungus_movement = atoi(value);
    } else if (MATCH("magtube_movement_rate")) {
        cf->magtube_movement_rate = atoi(value);
    } else if (MATCH("chopper_attack_rate")) {
        cf->chopper_attack_rate = atoi(value);
    } else if (MATCH("base_event_turns")) {
        cf->base_event_turns = clamp(atoi(value), 1, 1000);
    } else if (MATCH("base_psych")) {
        cf->base_psych = atoi(value);
    } else if (MATCH("nerve_staple_turns")) {
        cf->nerve_staple_turns = clamp(atoi(value), 0, 1000);
    } else if (MATCH("nerve_staple_mod")) {
        cf->nerve_staple_mod = atoi(value);
    } else if (MATCH("delay_drone_riots")) {
        cf->delay_drone_riots = atoi(value);
    } else if (MATCH("activate_skipped_units")) {
        cf->activate_skipped_units = atoi(value);
    } else if (MATCH("probe_action_fix")) {
        cf->probe_action_fix = atoi(value);
    } else if (MATCH("counter_espionage")) {
        cf->counter_espionage = atoi(value);
    } else if (MATCH("ignore_reactor_power")) {
        cf->ignore_reactor_power = atoi(value);
    } else if (MATCH("long_range_artillery")) {
        cf->long_range_artillery = atoi(value);
    } else if (MATCH("modify_upgrade_cost")) {
        cf->modify_upgrade_cost = atoi(value);
    } else if (MATCH("modify_unit_support")) {
        cf->modify_unit_support = atoi(value);
    } else if (MATCH("modify_unit_limit")) {
        cf->modify_unit_limit = atoi(value);
    } else if (MATCH("skip_default_balance")) {
        cf->skip_default_balance = atoi(value);
    } else if (MATCH("early_research_start")) {
        cf->early_research_start = atoi(value);
    } else if (MATCH("base_capture_fix")) {
        cf->base_capture_fix = atoi(value);
    } else if (MATCH("facility_capture_fix")) {
        cf->facility_capture_fix = atoi(value);
    } else if (MATCH("territory_border_fix")) {
        cf->territory_border_fix = atoi(value);
    } else if (MATCH("auto_relocate_hq")) {
        cf->auto_relocate_hq = atoi(value);
    } else if (MATCH("rebuild_secret_projects")) {
        cf->rebuild_secret_projects = atoi(value);
    } else if (MATCH("steal_energy_rate")) {
        cf->steal_energy_rate = clamp(atoi(value), 0, 1000);
    } else if (MATCH("simple_hurry_cost")) {
        cf->simple_hurry_cost = atoi(value);
    } else if (MATCH("eco_damage_fix")) {
        cf->eco_damage_fix = atoi(value);
    } else if (MATCH("clean_minerals")) {
        cf->clean_minerals = clamp(atoi(value), 0, 1000);
    } else if (MATCH("biology_lab_bonus")) {
        cf->biology_lab_bonus = clamp(atoi(value), 0, 1000);
    } else if (MATCH("spawn_fungal_towers")) {
        cf->spawn_fungal_towers = atoi(value);
    } else if (MATCH("spawn_spore_launchers")) {
        cf->spawn_spore_launchers = atoi(value);
    } else if (MATCH("spawn_sealurks")) {
        cf->spawn_sealurks = atoi(value);
    } else if (MATCH("spawn_battle_ogres")) {
        cf->spawn_battle_ogres = atoi(value);
    } else if (MATCH("planetpearls")) {
        cf->planetpearls = atoi(value);
    } else if (MATCH("modify_altitude_limit")) {
        cf->altitude_limit = (atoi(value) ? ALT_FOUR_ABOVE_SEA : ALT_THREE_ABOVE_SEA);
    } else if (MATCH("tile_output_limit")) {
        opt_list_parse(cf->tile_output_limit, buf, 3, 0, 100);
    } else if (MATCH("soil_improve_value")) {
        cf->soil_improve_value = clamp(atoi(value), 0, 10);
    } else if (MATCH("aquatic_bonus_minerals")) {
        cf->aquatic_bonus_minerals = atoi(value);
    } else if (MATCH("alien_guaranteed_techs")) {
        cf->alien_guaranteed_techs = atoi(value);
    } else if (MATCH("alien_early_start")) {
        cf->alien_early_start = atoi(value);
    } else if (MATCH("cult_early_start")) {
        cf->cult_early_start = atoi(value);
    } else if (MATCH("normal_elite_moves")) {
        cf->normal_elite_moves = atoi(value);
    } else if (MATCH("native_elite_moves")) {
        cf->native_elite_moves = atoi(value);
    } else if (MATCH("native_weak_until_turn")) {
        cf->native_weak_until_turn = clamp(atoi(value), 0, 1000);
    } else if (MATCH("native_lifecycle_levels")) {
        opt_list_parse(cf->native_lifecycle_levels, buf, 6, 0, 1000);
    } else if (MATCH("cost_factor")) {
        opt_list_parse(cf->cost_factor, buf, MaxDiffNum, 1, 100);
    } else if (MATCH("tech_cost_factor")) {
        opt_list_parse(cf->tech_cost_factor, buf, MaxDiffNum, 1, 1000);
    } else if (MATCH("content_pop_player")) {
        opt_list_parse(cf->content_pop_player, buf, MaxDiffNum, 0, 1000);
    } else if (MATCH("content_pop_computer")) {
        opt_list_parse(cf->content_pop_computer, buf, MaxDiffNum, 0, 1000);
    } else if (MATCH("unit_support_bonus")) {
        opt_list_parse(cf->unit_support_bonus, buf, MaxDiffNum, 0, 1000);
    } else if (MATCH("facility_talent_value")) {
        opt_list_parse(cf->facility_talent_value, buf, 6, 0, 1000);
    } else if (MATCH("facility_defense_value")) {
        opt_list_parse(cf->facility_defense_value, buf, 4, 0, 1000);
    } else if (MATCH("dream_twister_bonus")) {
        cf->dream_twister_bonus = clamp(atoi(value), 0, 1000);
    } else if (MATCH("neural_amplifier_bonus")) {
        cf->neural_amplifier_bonus = clamp(atoi(value), 0, 1000);
    } else if (MATCH("fungal_tower_bonus")) {
        cf->fungal_tower_bonus = clamp(atoi(value), 0, 1000);
    } else if (MATCH("planet_defense_bonus")) {
        cf->planet_defense_bonus = atoi(value);
    } else if (MATCH("sensor_defense_ocean")) {
        cf->sensor_defense_ocean = atoi(value);
    } else if (MATCH("intercept_max_range")) {
        cf->intercept_max_range = clamp(atoi(value), 0, 8);
    } else if (MATCH("collateral_damage_value")) {
        cf->collateral_damage_value = clamp(atoi(value), 0, 100);
    } else if (MATCH("repair_minimal")) {
        cf->repair_minimal = clamp(atoi(value), 0, 10);
    } else if (MATCH("repair_fungus")) {
        cf->repair_fungus = clamp(atoi(value), 0, 10);
    } else if (MATCH("repair_friendly")) {
        cf->repair_friendly = clamp(atoi(value), 0, 10);
    } else if (MATCH("repair_airbase")) {
        cf->repair_airbase = clamp(atoi(value), 0, 10);
    } else if (MATCH("repair_bunker")) {
        cf->repair_bunker = clamp(atoi(value), 0, 10);
    } else if (MATCH("repair_base")) {
        cf->repair_base = clamp(atoi(value), 0, 10);
    } else if (MATCH("repair_base_native")) {
        cf->repair_base_native = clamp(atoi(value), 0, 10);
    } else if (MATCH("repair_base_facility")) {
        cf->repair_base_facility = clamp(atoi(value), 0, 10);
    } else if (MATCH("repair_nano_factory")) {
        cf->repair_nano_factory = clamp(atoi(value), 0, 10);
    } else if (MATCH("repair_battle_ogre")) {
        cf->repair_battle_ogre = clamp(atoi(value), 0, 10);
    } else if (MATCH("minimal_popups")) {
        if (DEBUG) {
            cf->minimal_popups = atoi(value);
            cf->debug_verbose = !atoi(value);
        }
    } else if (MATCH("skip_event")) {
        int val = clamp(atoi(value), 0, 32);
        cf->skip_random_events = (!val ? 0 : cf->skip_random_events | (1 << (val - 1)));
    } else if (MATCH("skip_faction")) {
        int val = clamp(atoi(value), 0, 32);
        cf->skip_random_factions = (!val ? 0 : cf->skip_random_factions | (1 << (val - 1)));
    } else if (MATCH("skip_facility")) {
        int val = clamp(atoi(value), 0, 64);
        cf->skip_gov_facility = (!val ? 0 : cf->skip_gov_facility | (1 << (val - 1)));
    } else if (MATCH("crater")) {
        cf->landmarks.crater = max(0, atoi(value));
    } else if (MATCH("volcano")) {
        cf->landmarks.volcano = max(0, atoi(value));
    } else if (MATCH("jungle")) {
        cf->landmarks.jungle = max(0, atoi(value));
    } else if (MATCH("uranium")) {
        cf->landmarks.uranium = max(0, atoi(value));
    } else if (MATCH("sargasso")) {
        cf->landmarks.sargasso = max(0, atoi(value));
    } else if (MATCH("ruins")) {
        cf->landmarks.ruins = max(0, atoi(value));
    } else if (MATCH("dunes")) {
        cf->landmarks.dunes = max(0, atoi(value));
    } else if (MATCH("fresh")) {
        cf->landmarks.fresh = max(0, atoi(value));
    } else if (MATCH("mesa")) {
        cf->landmarks.mesa = max(0, atoi(value));
    } else if (MATCH("canyon")) {
        cf->landmarks.canyon = max(0, atoi(value));
    } else if (MATCH("geothermal")) {
        cf->landmarks.geothermal = max(0, atoi(value));
    } else if (MATCH("ridge")) {
        cf->landmarks.ridge = max(0, atoi(value));
    } else if (MATCH("borehole")) {
        cf->landmarks.borehole = max(0, atoi(value));
    } else if (MATCH("nexus")) {
        cf->landmarks.nexus = max(0, atoi(value));
    } else if (MATCH("unity")) {
        cf->landmarks.unity = max(0, atoi(value));
    } else if (MATCH("fossil")) {
        cf->landmarks.fossil = max(0, atoi(value));
    } else if (MATCH("label_pop_size")) {
        parse_format_args(label_pop_size, value, 4, StrBufLen);
    } else if (MATCH("label_pop_boom")) {
        parse_format_args(label_pop_boom, value, 0, StrBufLen);
    } else if (MATCH("label_nerve_staple")) {
        parse_format_args(label_nerve_staple, value, 1, StrBufLen);
    } else if (MATCH("label_captured_base")) {
        parse_format_args(label_captured_base, value, 1, StrBufLen);
    } else if (MATCH("label_stockpile_energy")) {
        parse_format_args(label_stockpile_energy, value, 1, StrBufLen);
    } else if (MATCH("label_sat_nutrient")) {
        parse_format_args(label_sat_nutrient, value, 1, StrBufLen);
    } else if (MATCH("label_sat_mineral")) {
        parse_format_args(label_sat_mineral, value, 1, StrBufLen);
    } else if (MATCH("label_sat_energy")) {
        parse_format_args(label_sat_energy, value, 1, StrBufLen);
    } else if (MATCH("label_eco_damage")) {
        parse_format_args(label_eco_damage, value, 2, StrBufLen);
    } else if (MATCH("label_base_surplus")) {
        parse_format_args(label_base_surplus, value, 3, StrBufLen);
    } else if (MATCH("label_unit_reactor")) {
        int len = strlen(buf);
        int j = 0;
        int k = 0;
        for (int i = 0; i < len && i < StrBufLen && k < 4; i++) {
            bool last = i == len - 1;
            if (buf[i] == ',' || last) {
                strncpy(label_unit_reactor[k], buf+j, i-j+last);
                label_unit_reactor[k][i-j+last] = '\0';
                j = i + 1;
                k++;
            }
        }
    } else if (MATCH("script_label")) {
        char* p = strupr(strtrim(buf));
        debug("script_label %s\n", p);
        movedlabels.insert(p);
    } else if (MATCH("music_label")) {
        char *p, *s, *k, *v;
        if ((p = strtok_r(buf, ",", &s)) != NULL) {
            k = strtrim(p);
            if ((p = strtok_r(NULL, ",", &s)) != NULL) {
                v = strtrim(p);
                if (strlen(k) && strlen(v)) {
                    debug("music_label %s = %s\n", k, v);
                    musiclabels[k] = v;
                }
            }
        }
    } else if (MATCH("faction_pair")) {
        char *p, *s;
        int k, v;
        if ((p = strtok_r(buf, ",", &s)) != NULL) {
            k = atoi(p);
            if ((p = strtok_r(NULL, ",", &s)) != NULL) {
                v = atoi(p);
                if (k > 0 && v > 0) {
                    debug("faction_pair %d %d\n", k-1, v-1);
                    faction_pair.push_back({k-1, v-1});
                }
            }
        }
    }
    // [WTP] configuratoin begin
    else if (MATCH("unit_support_supply")) {
        cf->unit_support_supply = stoi(value) != 0;
    }
    else if (MATCH("unit_support_probe")) {
        cf->unit_support_probe= stoi(value) != 0;
    }
    else if (MATCH("collect_statistics")) {
        cf->collect_statistics = stoi(value) != 0;
    }
    else if (MATCH("alternative_weapon_icon_selection_algorithm")) {
        cf->alternative_weapon_icon_selection_algorithm = (atoi(value) == 0 ? false : true);
    }
    else if (MATCH("alternative_prototype_cost_formula")) {
        cf->alternative_prototype_cost_formula = (atoi(value) == 0 ? false : true);
    }
    else if (MATCH("reactor_cost_factor")) {
        cf->reactor_cost_factor = atoi(value);
    }
    else if (MATCH("reactor_combat_bonus")) {
        cf->reactor_combat_bonus = atoi(value);
    }
    else if (MATCH("hurry_minimal_minerals")) {
        cf->hurry_minimal_minerals = (atoi(value) == 0 ? false : true);
    }
    else if (MATCH("flat_hurry_cost")) {
        cf->flat_hurry_cost = (atoi(value) == 0 ? false : true);
    }
    else if (MATCH("flat_hurry_cost_multiplier_unit")) {
        cf->flat_hurry_cost_multiplier_unit = std::max(1, atoi(value));
    }
    else if (MATCH("flat_hurry_cost_multiplier_facility")) {
        cf->flat_hurry_cost_multiplier_facility = std::max(1, atoi(value));
    }
    else if (MATCH("flat_hurry_cost_multiplier_project")) {
        cf->flat_hurry_cost_multiplier_project = std::max(1, atoi(value));
    }
	else if (MATCH("collateral_damage_defender_reactor")) {
		cf->collateral_damage_defender_reactor = (atoi(value) == 0 ? false : true);
	}
    else if (MATCH("sea_territory_distance_same_as_land")) {
        cf->sea_territory_distance_same_as_land = (atoi(value) == 0 ? false : true);
    }
    else if (MATCH("alternative_artillery_damage")) {
        cf->alternative_artillery_damage = (atoi(value) == 0 ? false : true);
    }
    else if (MATCH("disable_home_base_morale_effect")) {
        cf->disable_home_base_morale_effect = (atoi(value) == 0 ? false : true);
    }
    else if (MATCH("disable_current_base_morale_effect")) {
        cf->disable_current_base_morale_effect = (atoi(value) == 0 ? false : true);
    }
    else if (MATCH("default_morale_very_green")) {
        cf->default_morale_very_green = (atoi(value) == 0 ? false : true);
    }
    else if (MATCH("cloning_vats_disable_impunities"))
    {
        cf->cloning_vats_disable_impunities = (atoi(value) == 0 ? false : true);
    }
    else if (MATCH("cloning_vats_se_growth"))
    {
        cf->cloning_vats_se_growth = std::max(0, std::min(2, atoi(value)));
    }
    else if (MATCH("se_growth_rating_min"))
    {
        cf->se_growth_rating_min = std::min(0, atoi(value));
    }
    else if (MATCH("se_growth_rating_max"))
    {
        cf->se_growth_rating_max = std::max(0, std::min(9, atoi(value)));
    }
    else if (MATCH("pop_boom_requires_golden_age"))
    {
        cf->pop_boom_requires_golden_age = (atoi(value) == 0 ? false : true);
    }
    else if (MATCH("pop_boom_requires_growth_rating"))
    {
        cf->pop_boom_requires_growth_rating = atoi(value);
    }
    else if (MATCH("ocean_depth_multiplier"))
    {
        cf->ocean_depth_multiplier = atof(value);
    }
    else if (MATCH("pts_new_base_size_less_average"))
    {
        cf->pts_new_base_size_less_average = std::max(0, atoi(value));
    }
    else if (MATCH("hsa_does_not_kill_probe"))
    {
        cf->hsa_does_not_kill_probe = (atoi(value) == 0 ? false : true);
    }
    else if (MATCH("condenser_and_enricher_do_not_multiply_nutrients"))
    {
        cf->condenser_and_enricher_do_not_multiply_nutrients = (atoi(value) == 0 ? false : true);
    }
    else if (MATCH("alternative_tech_cost"))
    {
        cf->alternative_tech_cost = (atoi(value) == 0 ? false : true);
    }
    else if (MATCH("modified_probe_risks"))
    {
        cf->modified_probe_risks = (atoi(value) == 0 ? false : true);
    }
    else if (MATCH("probe_risk_procure_research_data"))
    {
        cf->probe_risk_procure_research_data = std::max(0, atoi(value));
    }
    else if (MATCH("sensor_offense"))
    {
        cf->sensor_offense = (atoi(value) == 0 ? false : true);
    }
    else if (MATCH("sensor_offense_ocean"))
    {
        cf->sensor_offense_ocean = (atoi(value) == 0 ? false : true);
    }
    else if (MATCH("break_treaty_before_fight"))
    {
        cf->break_treaty_before_fight = (atoi(value) == 0 ? false : true);
    }
    else if (MATCH("habitation_facility_growth_bonus"))
    {
        cf->habitation_facility_growth_bonus = atoi(value);
    }
    else if (MATCH("unit_upgrade_ignores_movement"))
    {
        cf->unit_upgrade_ignores_movement = (atoi(value) == 0 ? false : true);
    }
    else if (MATCH("ai_base_allowed_fungus_rocky"))
    {
        cf->ai_base_allowed_fungus_rocky = (atoi(value) == 0 ? false : true);
    }
    else if (MATCH("silent_vendetta_warning"))
    {
        cf->silent_vendetta_warning = (atoi(value) == 0 ? false : true);
    }
    else if (MATCH("design_cost_in_rows"))
    {
        cf->design_cost_in_rows = (atoi(value) == 0 ? false : true);
    }
    else if (MATCH("carry_over_nutrients"))
    {
        cf->carry_over_nutrients = (atoi(value) == 0 ? false : true);
    }
    else if (MATCH("carry_over_minerals"))
    {
        cf->carry_over_minerals = (atoi(value) == 0 ? false : true);
    }
    else if (MATCH("subversion_allow_stacked_units"))
    {
        cf->subversion_allow_stacked_units = (atoi(value) == 0 ? false : true);
    }
    else if (MATCH("alternative_subversion_and_mind_control"))
    {
        cf->alternative_subversion_and_mind_control = (atoi(value) == 0 ? false : true);
    }
    else if (MATCH("alternative_subversion_and_mind_control_scale"))
    {
        cf->alternative_subversion_and_mind_control_scale = std::max(0.0, atof(value));
    }
    else if (MATCH("alternative_subversion_unit_cost_multiplier"))
    {
        cf->alternative_subversion_unit_cost_multiplier = atof(value);
    }
    else if (MATCH("alternative_mind_control_nutrient_cost"))
    {
        cf->alternative_mind_control_nutrient_cost = atof(value);
    }
    else if (MATCH("alternative_mind_control_mineral_cost"))
    {
        cf->alternative_mind_control_mineral_cost = atof(value);
    }
    else if (MATCH("alternative_mind_control_energy_cost"))
    {
        cf->alternative_mind_control_energy_cost = atof(value);
    }
    else if (MATCH("alternative_mind_control_facility_cost_multiplier"))
    {
        cf->alternative_mind_control_facility_cost_multiplier = atof(value);
    }
    else if (MATCH("alternative_mind_control_project_cost_multiplier"))
    {
        cf->alternative_mind_control_project_cost_multiplier = atof(value);
    }
    else if (MATCH("alternative_mind_control_happiness_power_base"))
    {
        cf->alternative_mind_control_happiness_power_base = atof(value);
    }
    else if (MATCH("capture_base_destroys_facilities"))
    {
        cf->capture_base_destroys_facilities = (atoi(value) != 0);
    }
    else if (MATCH("alternative_support"))
    {
        cf->alternative_support = (atoi(value) != 0);
    }
    else if (MATCH("monetary_support"))
    {
        cf->monetary_support = (atoi(value) != 0);
    }
    else if (MATCH("monetary_support_free"))
    {
        opt_list_parse(cf->monetary_support_free, buf, 8, 0, 100);
    }
    else if (MATCH("monetary_support_cost"))
    {
        opt_list_parse(cf->monetary_support_cost, buf, 8, 0, 100);
    }
    else if (MATCH("instant_completion_fixed_minerals"))
    {
        cf->instant_completion_fixed_minerals = std::min(50, std::max(0, atoi(value)));
    }
    else if (MATCH("sensor_indestructible"))
    {
        cf->sensor_indestructible = (atoi(value) == 0 ? false : true);
    }
    else if (MATCH("artillery_duel_uses_bonuses"))
    {
        cf->artillery_duel_uses_bonuses = (atoi(value) == 0 ? false : true);
    }
    else if (MATCH("probe_combat_uses_bonuses"))
    {
        cf->probe_combat_uses_bonuses = (atoi(value) == 0 ? false : true);
    }
    else if (MATCH("probe_defense_penalty"))
    {
        cf->probe_defense_penalty = clamp(atoi(value), 0, 100);
    }
    else if (MATCH("disable_vanilla_base_hurry"))
    {
        cf->disable_vanilla_base_hurry = (atoi(value) == 0 ? false : true);
    }
    else if (MATCH("science_projects_alternative_labs_bonus"))
    {
        cf->science_projects_alternative_labs_bonus = (atoi(value) == 0 ? false : true);
    }
    else if (MATCH("science_projects_supercollider_labs_bonus"))
    {
        cf->science_projects_supercollider_labs_bonus = atoi(value);
    }
    else if (MATCH("science_projects_theoryofeverything_labs_bonus"))
    {
        cf->science_projects_theoryofeverything_labs_bonus = atoi(value);
    }
    else if (MATCH("science_projects_universaltranslator_labs_bonus"))
    {
        cf->science_projects_universaltranslator_labs_bonus = atoi(value);
    }
    else if (MATCH("disengagement_from_stack"))
    {
        cf->disengagement_from_stack = (atoi(value) == 0 ? false : true);
    }
    else if (MATCH("pressure_dome_minerals"))
    {
        cf->pressure_dome_minerals = std::max(0, atoi(value));
    }
    else if (MATCH("pressure_dome_recycling_tanks_bonus"))
    {
        cf->pressure_dome_recycling_tanks_bonus = (atoi(value) == 0 ? false : true);
    }
    else if (MATCH("tech_trade_likeability"))
    {
        cf->tech_trade_likeability = std::min(0x7F, std::max(0, atoi(value)));
    }
    else if (MATCH("conventional_power_psi_percentage"))
    {
        cf->conventional_power_psi_percentage = atoi(value);
    }
    else if (MATCH("aaa_range"))
    {
        cf->aaa_range = atoi(value);
    }
    else if (MATCH("base_psych_improved"))
    {
        cf->base_psych_improved = (atoi(value) == 0 ? false : true);
    }
    else if (MATCH("base_psych_cost"))
    {
        cf->base_psych_cost = atoi(value);
    }
    else if (MATCH("base_psych_economy_conversion_ratio"))
    {
        cf->base_psych_economy_conversion_ratio = atoi(value);
    }
    else if (MATCH("base_psych_facility_extra_power"))
    {
        cf->base_psych_facility_extra_power = atoi(value);
    }
    else if (MATCH("base_psych_police_extra_power"))
    {
        cf->base_psych_police_extra_power = atoi(value);
    }
    else if (MATCH("facility_terraforming_ecodamage_halved"))
    {
        cf->facility_terraforming_ecodamage_halved = (atoi(value) == 0 ? false : true);
    }
    else if (MATCH("tree_farm_yield_bonus_forest"))
    {
        opt_list_parse(cf->tree_farm_yield_bonus_forest, buf, 3, 0, 100);
    }
    else if (MATCH("hybrid_forest_yield_bonus_forest"))
    {
        opt_list_parse(cf->hybrid_forest_yield_bonus_forest, buf, 3, 0, 100);
    }
    else if (MATCH("recycling_tanks_mineral_multiplier"))
    {
        cf->recycling_tanks_mineral_multiplier = (atoi(value) == 0 ? false : true);
    }
    else if (MATCH("recycling_tanks_population_bonus"))
    {
        cf->recycling_tanks_population_bonus = (atoi(value) == 0 ? false : true);
    }
    else if (MATCH("genejack_factory_mineral_multiplier"))
    {
        cf->genejack_factory_mineral_multiplier = (atoi(value) == 0 ? false : true);
    }
    else if (MATCH("genejack_factory_mineral_bonus_flat_mine"))
    {
        cf->genejack_factory_mineral_bonus_flat_mine = atoi(value);
    }
    else if (MATCH("genejack_factory_mineral_bonus_rocky_mine"))
    {
        cf->genejack_factory_mineral_bonus_rocky_mine = atoi(value);
    }
    else if (MATCH("genejack_factory_mineral_bonus_mining_platform"))
    {
    	cf->genejack_factory_mineral_bonus_mining_platform = atoi(value);
    }
    else if (MATCH("energy_multipliers_tree_farm"))
    {
        opt_list_parse(cf->energy_multipliers_tree_farm, buf, 3, 0, 100);
    }
    else if (MATCH("energy_multipliers_hybrid_forest"))
    {
        opt_list_parse(cf->energy_multipliers_hybrid_forest, buf, 3, 0, 100);
    }
    else if (MATCH("energy_multipliers_centauri_preserve"))
    {
        opt_list_parse(cf->energy_multipliers_centauri_preserve, buf, 3, 0, 100);
    }
    else if (MATCH("energy_multipliers_temple_of_planet"))
    {
        opt_list_parse(cf->energy_multipliers_temple_of_planet, buf, 3, 0, 100);
    }
    else if (MATCH("echelon_mirror_bonus"))
    {
        cf->echelon_mirror_bonus = atoi(value);
    }
    else if (MATCH("base_inefficiency_alternative"))
    {
        cf->base_inefficiency_alternative = (atoi(value) == 0 ? false : true);
    }
    else if (MATCH("drone_riot_intensifies"))
    {
        cf->drone_riot_intensifies = (atoi(value) == 0 ? false : true);
    }
    else if (MATCH("se_morale_combat_bonus"))
    {
        cf->se_morale_combat_bonus = atoi(value);
    }
    else if (MATCH("se_police_excess_industry_bonus"))
    {
        cf->se_police_excess_industry_bonus = atoi(value) != 0;
    }
    else if (MATCH("facility_yield_bonus_biology_lab"))
    {
        opt_list_parse(cf->facility_yield_bonus_biology_lab, buf, 3, 0, 100);
    }
    else if (MATCH("worker_algorithm_enable_alternative"))
    {
        cf->worker_algorithm_enable_alternative = atoi(value) != 0;
    }
    else if (MATCH("worker_algorithm_growth_multiplier"))
    {
        cf->worker_algorithm_growth_multiplier = atof(value);
    }
    else if (MATCH("worker_algorithm_minimal_nutrient_surplus"))
    {
        cf->worker_algorithm_minimal_nutrient_surplus = atoi(value);
    }
    else if (MATCH("worker_algorithm_minimal_mineral_surplus"))
    {
        cf->worker_algorithm_minimal_mineral_surplus = atoi(value);
    }
    else if (MATCH("worker_algorithm_minimal_energy_surplus"))
    {
        cf->worker_algorithm_minimal_energy_surplus = atoi(value);
    }
    else if (MATCH("worker_algorithm_nutrient_preference"))
    {
        cf->worker_algorithm_nutrient_preference = atof(value);
    }
    else if (MATCH("worker_algorithm_mineral_preference"))
    {
        cf->worker_algorithm_mineral_preference = atof(value);
    }
    else if (MATCH("worker_algorithm_energy_preference"))
    {
        cf->worker_algorithm_energy_preference = atof(value);
    }
    else if (MATCH("diplomacy_improvement_chance_human_faction_revenge"))
    {
        cf->diplomacy_improvement_chance_human_faction_revenge = atoi(value);
    }
    else if (MATCH("diplomacy_improvement_chance_human_major_atrocity"))
    {
        cf->diplomacy_improvement_chance_human_major_atrocity = atoi(value);
    }
    else if (MATCH("diplomacy_improvement_chance_ai_faction_revenge"))
    {
        cf->diplomacy_improvement_chance_ai_faction_revenge = atoi(value);
    }
    else if (MATCH("diplomacy_improvement_chance_ai_major_atrocity"))
    {
        cf->diplomacy_improvement_chance_ai_major_atrocity = atoi(value);
    }
    else if (MATCH("diplomacy_aggressiveness_effect_interval"))
    {
        cf->diplomacy_aggressiveness_effect_interval = atoi(value);
    }
    else if (MATCH("diplomacy_se_choice_effect_interval"))
    {
        cf->diplomacy_se_choice_effect_interval = atoi(value);
    }
    else if (MATCH("diplomacy_probe_action_vendetta_global_friction"))
    {
        cf->diplomacy_probe_action_vendetta_global_friction = atoi(value);
    }
    else if (MATCH("bunker_ignores_terrain"))
    {
        cf->bunker_ignores_terrain = (atoi(value) == 0 ? false : true);
    }
    else if (MATCH("bunker_bonus_surface"))
    {
        cf->bunker_bonus_surface = atoi(value);
    }
    else if (MATCH("bunker_bonus_aerial"))
    {
        cf->bunker_bonus_aerial = atoi(value);
    }
    else if (MATCH("display_numeric_mood"))
    {
        cf->display_numeric_mood = (atoi(value) == 0 ? false : true);
    }
    else if (MATCH("manifold_harmonics_min_planet_rating"))
    {
        cf->manifold_harmonics_min_planet_rating = atoi(value);
    }
    else if (MATCH("fungus_terrain_bonus"))
    {
        cf->fungus_terrain_bonus = (atoi(value) == 0 ? false : true);
    }
    else if (MATCH("promotion_probability_denominator"))
    {
        cf->promotion_probability_denominator = atoi(value);
    }
    else if (MATCH("lab_mineral_worth"))
    {
        cf->lab_mineral_worth = atof(value);
    }
    else if (MATCH("move_points"))
    {
        cf->move_points = atoi(value);
    }
    else if (MATCH("move_cost_road"))
    {
        cf->move_cost_road = atoi(value);
    }
    else if (MATCH("move_cost_magtube"))
    {
        cf->move_cost_magtube = atoi(value);
    }
    else if (MATCH("road_magtube_fixed_movement_rate"))
    {
        cf->road_magtube_fixed_movement_rate = (atoi(value) == 0 ? false : true);
    }
    else if (MATCH("fuel_nanocell_ship_bonus"))
    {
        cf->fuel_nanocell_ship_bonus = atoi(value);
    }
    else if (MATCH("right_of_passage_road"))
    {
        cf->right_of_passage_road = std::max(0, std::min(2, atoi(value)));
    }
    else if (MATCH("right_of_passage_magtube"))
    {
        cf->right_of_passage_magtube = std::max(0, std::min(2, atoi(value)));
    }
    else if (MATCH("scorched_earth"))
    {
        cf->scorched_earth = atoi(value) != 0;
    }
    else if (MATCH("destroy_captured_base_defense"))
    {
        cf->destroy_captured_base_defense = atoi(value) != 0;
	}
    else if (MATCH("facility_field_defense_bonus"))
    {
        opt_list_parse(cf->facility_field_defense_bonus, buf, 4, 0, 1000);
    }
    else if (MATCH("needlejet_air_superiority_required"))
    {
        cf->needlejet_air_superiority_required = atoi(value) != 0;
    }
    else if (MATCH("datalinks_sort"))
    {
        cf->datalinks_sort = atoi(value) != 0;
    }
    else if (MATCH("datalinks_window_expand"))
    {
        cf->datalinks_window_expand = atoi(value) != 0;
    }
    else if (MATCH("datalinks_text_font"))
    {
        int len = strlen(buf);
        int j = 0;
        int tokenIndex = 0;
        for (int i = 0; i < len && tokenIndex < 3; i++)
		{
            bool last = i == len - 1;
            if (buf[i] == ',' || last)
            {
				if (i-j+last > 0)
				{
					switch (tokenIndex)
					{
					case 0:
						strncpy(cf->datalinks_text_font_name, buf+j, i-j+last);
						break;
					case 1:
						cf->datalinks_text_font_bold = *(buf+j) == '0' ? false : true;
						break;
					case 2:
						cf->datalinks_text_font_size = atoi(buf+j);
					}
				}
                j = i + 1;
                tokenIndex++;
            }
        }
    }
    else if (MATCH("datalinks_menu_font"))
    {
        int len = strlen(buf);
        int j = 0;
        int tokenIndex = 0;
        for (int i = 0; i < len && tokenIndex < 3; i++)
		{
            bool last = i == len - 1;
            if (buf[i] == ',' || last)
            {
				if (i-j+last > 0)
				{
					switch (tokenIndex)
					{
					case 0:
						strncpy(cf->datalinks_menu_font_name, buf+j, i-j+last);
						break;
					case 1:
						cf->datalinks_menu_font_bold = *(buf+j) == '0' ? false : true;
						break;
					case 2:
						cf->datalinks_menu_font_size = atoi(buf+j);
					}
				}
                j = i + 1;
                tokenIndex++;
            }
        }
    }
	else if (MATCH("merchant_exchange_energy_yield"))
    {
        cf->merchant_exchange_energy_yield = atoi(value);
    }
	else if (MATCH("merchant_exchange_energy_yield_all_tiles"))
    {
        cf->merchant_exchange_energy_yield_all_tiles = (atoi(value) == 0 ? false : true);
    }
	else if (MATCH("merchant_exchange_energy_yield_all_bases"))
    {
        cf->merchant_exchange_energy_yield_all_bases = (atoi(value) == 0 ? false : true);
    }
	else if (MATCH("merchant_exchange_commerce_bonus"))
    {
        cf->merchant_exchange_commerce_bonus = atoi(value);
    }
	else if (MATCH("unit_support_energy_credits"))
    {
        cf->unit_support_energy_credits = atoi(value);
    }
	else if (MATCH("base_psych_screen_show_numbers"))
    {
        cf->base_psych_screen_show_numbers = atoi(value);
    }
	else if (MATCH("base_psych_screen_font_name"))
    {
        strncpy(cf->base_psych_screen_font_name, value, StrBufLen - 1);
    }
	else if (MATCH("base_psych_screen_font_size"))
    {
        cf->base_psych_screen_font_size = atoi(value);
    }
	else if (MATCH("base_psych_screen_font_style"))
    {
        cf->base_psych_screen_font_style = atoi(value);
    }
	else if (MATCH("ai_useWTPAlgorithms"))
    {
        cf->ai_useWTPAlgorithms = (atoi(value) == 0 ? false : true);
    }
    else if (MATCH("wtp_enabled_factions"))
    {
    	for (int factionId = 1; factionId < MaxPlayerNum; factionId++)
		{
			cf->wtp_enabled_factions[factionId] = (value[factionId - 1] == '0' ? false : true);
		}
    }
    else if (MATCH("ai_resource_score_nutrient"))
    {
        cf->ai_resource_score_nutrient = atof(value);
    }
    else if (MATCH("ai_resource_score_mineral"))
    {
        cf->ai_resource_score_mineral = atof(value);
    }
    else if (MATCH("ai_resource_score_energy"))
    {
        cf->ai_resource_score_energy = atof(value);
    }
    else if (MATCH("ai_characteristic_time_a"))
    {
        cf->ai_characteristic_time_a = atof(value);
    }
    else if (MATCH("ai_characteristic_time_b"))
    {
        cf->ai_characteristic_time_b = atof(value);
    }
    else if (MATCH("ai_faction_mineral_a0"))
    {
        cf->ai_faction_mineral_a0 = atof(value);
    }
    else if (MATCH("ai_faction_mineral_a1"))
    {
        cf->ai_faction_mineral_a1 = atof(value);
    }
    else if (MATCH("ai_faction_mineral_a2"))
    {
        cf->ai_faction_mineral_a2 = atof(value);
    }
    else if (MATCH("ai_faction_budget_a0"))
    {
        cf->ai_faction_budget_a0 = atof(value);
    }
    else if (MATCH("ai_faction_budget_a1"))
    {
        cf->ai_faction_budget_a1 = atof(value);
    }
    else if (MATCH("ai_faction_budget_a2"))
    {
        cf->ai_faction_budget_a2 = atof(value);
    }
    else if (MATCH("ai_faction_budget_a3"))
    {
        cf->ai_faction_budget_a3 = atof(value);
    }
    else if (MATCH("ai_statistics_base_mineral_intake_sqrt_a"))
    {
        cf->ai_statistics_base_mineral_intake_sqrt_a = atof(value);
    }
    else if (MATCH("ai_statistics_base_mineral_intake_sqrt_b"))
    {
        cf->ai_statistics_base_mineral_intake_sqrt_b = atof(value);
    }
    else if (MATCH("ai_statistics_base_mineral_intake_sqrt_c"))
    {
        cf->ai_statistics_base_mineral_intake_sqrt_c = atof(value);
    }
    else if (MATCH("ai_base_mineral_intake_a"))
    {
        cf->ai_base_mineral_intake_a = atof(value);
    }
    else if (MATCH("ai_base_mineral_intake_b"))
    {
        cf->ai_base_mineral_intake_b = atof(value);
    }
    else if (MATCH("ai_base_mineral_intake_c"))
    {
        cf->ai_base_mineral_intake_c = atof(value);
    }
    else if (MATCH("ai_base_mineral_intake2_a"))
    {
        cf->ai_base_mineral_intake2_a = atof(value);
    }
    else if (MATCH("ai_base_mineral_intake2_b"))
    {
        cf->ai_base_mineral_intake2_b = atof(value);
    }
    else if (MATCH("ai_base_mineral_multiplier_a"))
    {
        cf->ai_base_mineral_multiplier_a = atof(value);
    }
    else if (MATCH("ai_base_mineral_multiplier_b"))
    {
        cf->ai_base_mineral_multiplier_b = atof(value);
    }
    else if (MATCH("ai_base_mineral_multiplier_c"))
    {
        cf->ai_base_mineral_multiplier_c = atof(value);
    }
    else if (MATCH("ai_base_budget_intake_a"))
    {
        cf->ai_base_budget_intake_a = atof(value);
    }
    else if (MATCH("ai_base_budget_intake_b"))
    {
        cf->ai_base_budget_intake_b = atof(value);
    }
    else if (MATCH("ai_base_budget_intake2_a"))
    {
        cf->ai_base_budget_intake2_a = atof(value);
    }
    else if (MATCH("ai_base_budget_intake2_b"))
    {
        cf->ai_base_budget_intake2_b = atof(value);
    }
    else if (MATCH("ai_base_budget_intake2_c"))
    {
        cf->ai_base_budget_intake2_c = atof(value);
    }
    else if (MATCH("ai_base_budget_multiplier_a"))
    {
        cf->ai_base_budget_multiplier_a = atof(value);
    }
    else if (MATCH("ai_base_budget_multiplier_b"))
    {
        cf->ai_base_budget_multiplier_b = atof(value);
    }
    else if (MATCH("ai_base_budget_multiplier_c"))
    {
        cf->ai_base_budget_multiplier_c = atof(value);
    }
    else if (MATCH("ai_worker_count_a"))
    {
        cf->ai_worker_count_a = atof(value);
    }
    else if (MATCH("ai_worker_count_b"))
    {
        cf->ai_worker_count_b = atof(value);
    }
    else if (MATCH("ai_worker_count_c"))
    {
        cf->ai_worker_count_c = atof(value);
    }
    else if (MATCH("ai_base_size_a"))
    {
        cf->ai_base_size_a = atof(value);
    }
    else if (MATCH("ai_base_size_b"))
    {
        cf->ai_base_size_b = atof(value);
    }
    else if (MATCH("ai_base_size_c"))
    {
        cf->ai_base_size_c = atof(value);
    }
    else if (MATCH("ai_statistics_base_growth_a"))
    {
        cf->ai_statistics_base_growth_a = atof(value);
    }
    else if (MATCH("ai_statistics_base_growth_b"))
    {
        cf->ai_statistics_base_growth_b = atof(value);
    }
    else if (MATCH("ai_committedTargetGainMargin"))
    {
        cf->ai_committedTargetGainMargin = atof(value);
    }
    else if (MATCH("ai_committedTargetGainMargin_colony"))
    {
        cf->ai_committedTargetGainMargin_colony = atof(value);
    }
    else if (MATCH("ai_committedTargetGainMargin_pod"))
    {
        cf->ai_committedTargetGainMargin_pod = atof(value);
    }
    else if (MATCH("ai_combatEffectVerification"))
    {
        cf->ai_combatEffectVerification = atoi(value);
    }
    else if (MATCH("ai_experimentFaction"))
    {
        cf->ai_experimentFaction = atoi(value);
    }
    else if (MATCH("ai_citizen_income"))
    {
        cf->ai_citizen_income = atof(value);
    }
    else if (MATCH("ai_production_priority_coefficient"))
    {
        cf->ai_production_priority_coefficient = atof(value);
    }
    else if (MATCH("ai_production_vanilla_priority_unit"))
    {
        cf->ai_production_vanilla_priority_unit = atof(value);
    }
    else if (MATCH("ai_production_vanilla_priority_facility"))
    {
        cf->ai_production_vanilla_priority_facility = atof(value);
    }
    else if (MATCH("ai_production_vanilla_priority_project"))
    {
        cf->ai_production_vanilla_priority_project = atof(value);
    }
    else if (MATCH("ai_production_project_mineral_surplus_fraction"))
    {
        cf->ai_production_project_mineral_surplus_fraction = atof(value);
    }
    else if (MATCH("ai_production_priority_facility_psych"))
    {
        cf->ai_production_priority_facility_psych = atof(value);
    }
    else if (MATCH("ai_production_threat_coefficient_human"))
    {
        cf->ai_production_threat_coefficient_human = atof(value);
    }
    else if (MATCH("ai_production_threat_coefficient_vendetta"))
    {
        cf->ai_production_threat_coefficient_vendetta = atof(value);
    }
    else if (MATCH("ai_production_threat_coefficient_pact"))
    {
        cf->ai_production_threat_coefficient_pact = atof(value);
    }
    else if (MATCH("ai_production_threat_coefficient_treaty"))
    {
        cf->ai_production_threat_coefficient_treaty = atof(value);
    }
    else if (MATCH("ai_production_threat_coefficient_other"))
    {
        cf->ai_production_threat_coefficient_other = atof(value);
    }
    else if (MATCH("ai_production_pod_bonus"))
    {
        cf->ai_production_pod_bonus = atof(value);
    }
    else if (MATCH("ai_production_pod_bonus_sea"))
    {
        cf->ai_production_pod_bonus_sea = atof(value);
    }
    else if (MATCH("ai_production_pod_popping_priority"))
    {
        cf->ai_production_pod_popping_priority = atof(value);
    }
    else if (MATCH("ai_production_expansion_priority"))
    {
        cf->ai_production_expansion_priority = atof(value);
    }
    else if (MATCH("ai_production_combat_unit_turns_limit"))
    {
        cf->ai_production_combat_unit_turns_limit = atoi(value);
    }
    else if (MATCH("ai_production_unit_min_mineral_surplus"))
    {
        cf->ai_production_unit_min_mineral_surplus = atoi(value);
    }
    else if (MATCH("ai_production_improvement_priority_sea"))
    {
        cf->ai_production_improvement_priority_sea = atof(value);
    }
    else if (MATCH("ai_production_improvement_priority_land"))
    {
        cf->ai_production_improvement_priority_land = atof(value);
    }
    else if (MATCH("ai_production_naval_yard_defense_priority"))
    {
        cf->ai_production_naval_yard_defense_priority = atof(value);
    }
    else if (MATCH("ai_production_aerospace_complex_defense_priority"))
    {
        cf->ai_production_aerospace_complex_defense_priority = atof(value);
    }
    else if (MATCH("ai_production_inflation"))
    {
        cf->ai_production_inflation = atof(value);
    }
    else if (MATCH("ai_production_income_interest_rate"))
    {
        cf->ai_production_income_interest_rate = atof(value);
    }
    else if (MATCH("ai_production_transport_priority"))
    {
        cf->ai_production_transport_priority = atof(value);
    }
    else if (MATCH("ai_transport_class_weight_colony"))
    {
        cf->ai_transport_class_weight_colony = atof(value);
    }
    else if (MATCH("ai_transport_class_weight_former"))
    {
        cf->ai_transport_class_weight_former = atof(value);
    }
    else if (MATCH("ai_transport_class_weight_other"))
    {
        cf->ai_transport_class_weight_other = atof(value);
    }
    else if (MATCH("ai_transport_closing_turns"))
    {
        cf->ai_transport_closing_turns = atof(value);
    }
    else if (MATCH("ai_transport_colony_min_coefficient"))
    {
        cf->ai_transport_colony_min_coefficient = atof(value);
    }
    else if (MATCH("ai_transport_allowed_wait"))
    {
        cf->ai_transport_allowed_wait = atof(value);
    }
    else if (MATCH("ai_transport_sea_area"))
    {
        cf->ai_transport_sea_area = atoi(value);
    }
    else if (MATCH("ai_transport_crossing_interval"))
    {
        cf->ai_transport_crossing_interval = atof(value);
    }
    else if (MATCH("ai_transport_disband_interval"))
    {
        cf->ai_transport_disband_interval = atoi(value);
    }
    else if (MATCH("ai_transport_combat_goal_time"))
    {
        cf->ai_transport_combat_goal_time = atof(value);
    }
    else if (MATCH("ai_production_expansion_coverage_full"))
    {
        cf->ai_production_expansion_coverage_full = atof(value);
    }
    else if (MATCH("ai_production_expansion_coverage_stop"))
    {
        cf->ai_production_expansion_coverage_stop = atof(value);
    }
    else if (MATCH("ai_production_transport_seats_per_sea_base"))
    {
        cf->ai_production_transport_seats_per_sea_base = atof(value);
    }
    else if (MATCH("ai_production_support_ratio"))
    {
        cf->ai_production_support_ratio = atof(value);
    }
    else if (MATCH("ai_production_base_probe_priority"))
    {
        cf->ai_production_base_probe_priority = atof(value);
    }
    else if (MATCH("ai_production_offensive_probe_ratio"))
    {
        cf->ai_production_offensive_probe_ratio = atof(value);
    }
    else if (MATCH("ai_production_offensive_probe_gain"))
    {
        cf->ai_production_offensive_probe_gain = atof(value);
    }
    else if (MATCH("ai_production_base_protection_priority"))
    {
        cf->ai_production_base_protection_priority = atof(value);
    }
    else if (MATCH("ai_production_combat_priority"))
    {
        cf->ai_production_combat_priority = atof(value);
    }
    else if (MATCH("ai_production_alien_combat_priority"))
    {
        cf->ai_production_alien_combat_priority = atof(value);
    }
    else if (MATCH("ai_production_global_combat_superiority_land"))
    {
        cf->ai_production_global_combat_superiority_land = atof(value);
    }
    else if (MATCH("ai_production_global_combat_superiority_sea"))
    {
        cf->ai_production_global_combat_superiority_sea = atof(value);
    }
    else if (MATCH("ai_production_combat_unit_proportions"))
    {
		char *token;
		const char *delimiter = ",";
		token = strtok((char *)value, delimiter);
		for(int i = 0; i < 3 && token != nullptr; i++, token = strtok(nullptr, delimiter))
		{
			cf->ai_production_combat_unit_proportions[i] = atof(token);
		}
    }
    else if (MATCH("ai_production_current_project_priority_build_time"))
    {
		cf->ai_production_current_project_priority_build_time = atof(value);
    }
    else if (MATCH("ai_production_defensive_facility_threat_threshold"))
    {
		cf->ai_production_defensive_facility_threat_threshold = atof(value);
    }
    else if (MATCH("ai_production_priority_police"))
    {
        cf->ai_production_priority_police = atof(value);
    }
    else if (MATCH("ai_production_survival_effect_a"))
    {
        cf->ai_production_survival_effect_a = atof(value);
    }
    else if (MATCH("ai_production_survival_effect_b"))
    {
        cf->ai_production_survival_effect_b = atof(value);
    }
    else if (MATCH("ai_production_survival_effect_c"))
    {
        cf->ai_production_survival_effect_c = atof(value);
    }
    else if (MATCH("ai_production_survival_effect_d"))
    {
        cf->ai_production_survival_effect_d = atof(value);
    }
    else if (MATCH("ai_expansion_weight_deep"))
    {
        cf->ai_expansion_weight_deep = atof(value);
    }
    else if (MATCH("ai_expansion_tile_decay"))
    {
        cf->ai_expansion_tile_decay = atof(value);
    }
    else if (MATCH("ai_expansion_site_value_scale"))
    {
        cf->ai_expansion_site_value_scale = atof(value);
    }
    else if (MATCH("ai_expansion_travel_time_scale"))
    {
        cf->ai_expansion_travel_time_scale = atof(value);
    }
    else if (MATCH("ai_expansion_coastal_base_large"))
    {
        cf->ai_expansion_coastal_base_large = atof(value);
    }
    else if (MATCH("ai_expansion_coastal_base_small"))
    {
        cf->ai_expansion_coastal_base_small = atof(value);
    }
    else if (MATCH("ai_expansion_ocean_connection_base"))
    {
        cf->ai_expansion_ocean_connection_base = atof(value);
    }
    else if (MATCH("ai_expansion_coastal_base_small_land"))
    {
        cf->ai_expansion_coastal_base_small_land = atof(value);
    }
    else if (MATCH("ai_expansion_radius_overlap_ignored"))
    {
        cf->ai_expansion_radius_overlap_ignored = atoi(value);
    }
    else if (MATCH("ai_expansion_radius_overlap_coefficient"))
    {
        cf->ai_expansion_radius_overlap_coefficient = atof(value);
    }
    else if (MATCH("ai_expansion_internal_border_connection_coefficient"))
    {
        cf->ai_expansion_internal_border_connection_coefficient = atof(value);
    }
    else if (MATCH("ai_expansion_external_border_connection_coefficient"))
    {
        cf->ai_expansion_external_border_connection_coefficient = atof(value);
    }
    else if (MATCH("ai_expansion_land_use_coefficient"))
    {
        cf->ai_expansion_land_use_coefficient = atof(value);
    }
    else if (MATCH("ai_expansion_placement_coefficient"))
    {
        cf->ai_expansion_placement_coefficient = atof(value);
    }
    else if (MATCH("ai_terraforming_nutrientWeight"))
    {
        cf->ai_terraforming_nutrientWeight = atof(value);
    }
    else if (MATCH("ai_terraforming_nutrientGrowthMultiplier"))
    {
        cf->ai_terraforming_nutrientGrowthMultiplier = atof(value);
    }
    else if (MATCH("ai_terraforming_mineralWeight"))
    {
        cf->ai_terraforming_mineralWeight = atof(value);
    }
    else if (MATCH("ai_terraforming_energyWeight"))
    {
        cf->ai_terraforming_energyWeight = atof(value);
    }
    else if (MATCH("ai_terraforming_land_rocky_tile_threshold"))
    {
        cf->ai_terraforming_land_rocky_tile_threshold = atof(value);
    }
    else if (MATCH("ai_terraforming_travel_time_multiplier"))
    {
        cf->ai_terraforming_travel_time_multiplier = atof(value);
    }
    else if (MATCH("ai_terraforming_networkValueIncomeImprovement"))
    {
        cf->ai_terraforming_networkValueIncomeImprovement = atof(value);
    }
    else if (MATCH("ai_terraforming_networkDensityThreshold"))
    {
        cf->ai_terraforming_networkDensityThreshold = atof(value);
    }
    else if (MATCH("ai_terraforming_nearbyForestKelpPenalty"))
    {
        cf->ai_terraforming_nearbyForestKelpPenalty = atof(value);
    }
    else if (MATCH("ai_terraforming_siteOpportunityCost"))
    {
        cf->ai_terraforming_siteOpportunityCost = atof(value);
    }
    else if (MATCH("ai_terraforming_raiseLandPayoffTime"))
    {
        cf->ai_terraforming_raiseLandPayoffTime = atof(value);
    }
    else if (MATCH("ai_terraforming_sensorValue"))
    {
        cf->ai_terraforming_sensorValue = atof(value);
    }
    else if (MATCH("ai_terraforming_sensorBorderRange"))
    {
        cf->ai_terraforming_sensorBorderRange = atof(value);
    }
    else if (MATCH("ai_terraforming_sensorShoreRange"))
    {
        cf->ai_terraforming_sensorShoreRange = atof(value);
    }
    else if (MATCH("ai_terraforming_bunkerValue"))
    {
        cf->ai_terraforming_bunkerValue = atof(value);
    }
    else if (MATCH("ai_terraforming_bunkerBorderRange"))
    {
        cf->ai_terraforming_bunkerBorderRange = atof(value);
    }
    else if (MATCH("ai_terraforming_landBridgeValue"))
    {
        cf->ai_terraforming_landBridgeValue = atof(value);
    }
    else if (MATCH("ai_terraforming_landBridgeRangeScale"))
    {
        cf->ai_terraforming_landBridgeRangeScale = atof(value);
    }
    else if (MATCH("ai_terraforming_landBridgeLogisticsValue"))
    {
        cf->ai_terraforming_landBridgeLogisticsValue = atof(value);
    }
    else if (MATCH("ai_terraforming_futureCitizenSlotCount"))
    {
        cf->ai_terraforming_futureCitizenSlotCount = atoi(value);
    }
    else if (MATCH("ai_combat_enemy_unit_value_coefficient"))
    {
        cf->ai_combat_enemy_unit_value_coefficient = atof(value);
    }
    else if (MATCH("ai_combat_unit_value_offense_coefficient"))
    {
        cf->ai_combat_unit_value_offense_coefficient = atof(value);
    }
    else if (MATCH("ai_combat_unit_value_defense_coefficient"))
    {
        cf->ai_combat_unit_value_defense_coefficient = atof(value);
    }
    else if (MATCH("ai_combat_unit_value_speed_coefficient"))
    {
        cf->ai_combat_unit_value_speed_coefficient = atof(value);
    }
    else if (MATCH("ai_base_threat_travel_time_scale"))
    {
        cf->ai_base_threat_travel_time_scale = atof(value);
    }
    else if (MATCH("ai_base_threat_alien_floor"))
    {
        cf->ai_base_threat_alien_floor = atof(value);
    }
    else if (MATCH("ai_base_threat_approach_power"))
    {
        cf->ai_base_threat_approach_power = atof(value);
    }
    else if (MATCH("ai_base_threat_kill_weight"))
    {
        cf->ai_base_threat_kill_weight = atof(value);
    }
    else if (MATCH("ai_base_threat_attraction_power"))
    {
        cf->ai_base_threat_attraction_power = atof(value);
    }
    else if (MATCH("ai_base_threat_screen_pass_chance"))
    {
        cf->ai_base_threat_screen_pass_chance = atof(value);
    }
    else if (MATCH("ai_base_threat_multiplier"))
    {
        cf->ai_base_threat_multiplier = atof(value);
    }
    else if (MATCH("ai_base_threat_margin"))
    {
        cf->ai_base_threat_margin = atof(value);
    }
    else if (MATCH("ai_base_threat_exponent"))
    {
        cf->ai_base_threat_exponent = atof(value);
    }
    else if (MATCH("ai_base_defense_band"))
    {
        cf->ai_base_defense_band = atof(value);
    }
    else if (MATCH("ai_base_threat_bombardment_rounds"))
    {
        cf->ai_base_threat_bombardment_rounds = atof(value);
    }
    else if (MATCH("ai_combat_travel_time_scale"))
    {
        cf->ai_combat_travel_time_scale = atof(value);
    }
    else if (MATCH("ai_defense_travel_time_scale"))
    {
        cf->ai_defense_travel_time_scale = atof(value);
    }
    else if (MATCH("ai_race_colony_range"))
    {
        cf->ai_race_colony_range = atoi(value);
    }
    else if (MATCH("ai_combat_priority_repair"))
    {
        cf->ai_combat_priority_repair = atof(value);
    }
    else if (MATCH("ai_combat_priority_repair_partial"))
    {
        cf->ai_combat_priority_repair_partial = atof(value);
    }
    else if (MATCH("ai_combat_priority_monolith_upgrade"))
    {
        cf->ai_combat_priority_monolith_upgrade = atof(value);
    }
    else if (MATCH("ai_combat_attack_priority_base"))
    {
        cf->ai_combat_attack_priority_base = atof(value);
    }
    else if (MATCH("ai_combat_target_budget"))
    {
        cf->ai_combat_target_budget = atoi(value);
    }
    else if (MATCH("ai_march_radius"))
    {
        cf->ai_march_radius = atof(value);
    }
    else if (MATCH("ai_march_commitment"))
    {
        cf->ai_march_commitment = atof(value);
    }
    else if (MATCH("ai_hunt_radius"))
    {
        cf->ai_hunt_radius = atoi(value);
    }
    else if (MATCH("ai_combat_alien_artillery_value"))
    {
        cf->ai_combat_alien_artillery_value = atof(value);
    }
    else if (MATCH("ai_combat_fungal_tower_value"))
    {
        cf->ai_combat_fungal_tower_value = atof(value);
    }
    else if (MATCH("ai_combat_advantage"))
    {
        cf->ai_combat_advantage = atof(value);
    }
    else if (MATCH("ai_combat_field_attack_base_proximity_scale"))
    {
        cf->ai_combat_field_attack_base_proximity_scale = atoi(value);
    }
    else if (MATCH("ai_combat_strength_increase_value"))
    {
        cf->ai_combat_strength_increase_value = atof(value);
    }
    else if (MATCH("ai_combat_winning_probability_a"))
    {
        cf->ai_combat_winning_probability_a = atof(value);
    }
    else if (MATCH("ai_combat_winning_probability_b"))
    {
        cf->ai_combat_winning_probability_b = atof(value);
    }
    else if (MATCH("ai_combat_sea_base_threat_coefficient"))
    {
        cf->ai_combat_sea_base_threat_coefficient = atof(value);
    }
    else if (MATCH("ai_combat_strength_destruction_gain"))
    {
        cf->ai_combat_strength_destruction_gain = atof(value);
    }
    else if (MATCH("ai_combat_healing_chance"))
    {
        cf->ai_combat_healing_chance = atof(value);
    }
    else if (MATCH("ai_combat_proximity_dest_time_coefficient"))
    {
        cf->ai_combat_proximity_dest_time_coefficient = atof(value);
    }
    else if (MATCH("ai_combat_damage_destruction_value_coefficient"))
    {
        cf->ai_combat_damage_destruction_value_coefficient = atof(value);
    }
    // =WTP= configuratoin end
    else {
        return opt_handle_error(section, name);
    }
    #undef MATCH
    return 1;
}

int opt_handle_error(const char* section, const char* name) {
    static bool unknown_option = false;
    char msg[1024] = {};
    if (!unknown_option) {
        // [WTP]
        // compact message: a long option name did not fit the dialog
        /*
        snprintf(msg, sizeof(msg),
            "Unknown configuration option detected in thinker.ini.\n"
            "Game might not work as intended.\n"
            "Header: %s\n"
            "Option: %s\n",
            section, name);
        */
        snprintf(msg, sizeof(msg),
            "Unknown thinker.ini option under [%s]:\n"
            "%s",
            section, name);
        //
        MessageBoxA(0, msg, MOD_VERSION, MB_OK | MB_ICONWARNING);
    }
    unknown_option = true;
    return 0;
}

int opt_list_parse(int32_t* dst, char* src, int num, int min_val, int max_val) {
    const char *d=",";
    char *s, *p;
    p = strtok_r(src, d, &s);
    for (int i = 0; i < num && p != NULL; i++, p = strtok_r(NULL, d, &s)) {
        dst[i] = clamp(atoi(p), min_val, max_val);
    }
    return 0;
}

static bool is_save_file(const std::string& path) {
    if (path.length() < 4) {
        return false;
    }
    std::string lower = path;
    for (auto& c : lower) {
        c = towlower(c);
    }
    return lower.find(".sav") != std::wstring::npos;
}

int cmd_parse(Config* cf) {
    int argc;
    LPWSTR* argv;
    argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) {
        return 0;
    }
    for (int i = 1; i < argc; i++) {
        char buf[MAX_PATH] = {};
        if (!WideCharToMultiByte(CP_ACP, 0, argv[i], -1, buf, sizeof(buf), NULL, NULL)) {
            continue;
        }
        debug("cmd_parse %d %d %s\n", i, strlen(buf), buf);
        if (wcscmp(argv[i], L"-smac") == 0) {
            cf->smac_only = 1;
        } else if (wcscmp(argv[i], L"-native") == 0) {
            cf->video_mode = VM_Native;
        } else if (wcscmp(argv[i], L"-screen") == 0) {
            cf->video_mode = VM_Custom;
        } else if (wcscmp(argv[i], L"-windowed") == 0) {
            cf->video_mode = VM_Window;
        } else if (wcscmp(argv[i], L"-autoplay") == 0) {
            autoplay.active = true;
        } else if (wcscmp(argv[i], L"-keepdraw") == 0) {
            autoplay.stubDraws = false;
        } else if (wcscmp(argv[i], L"-turns") == 0 && i + 1 < argc) {
            autoplay.turns = std::max(1, _wtoi(argv[++i]));
        } else if (wcscmp(argv[i], L"-stats") == 0 && i + 1 < argc) {
            char path[MAX_PATH] = {};
            if (WideCharToMultiByte(CP_ACP, 0, argv[++i], -1, path, sizeof(path), NULL, NULL)) {
                autoplay.statsPath = path;
            }
        } else if (wcscmp(argv[i], L"-savegame") == 0 && i + 1 < argc) {
            char path[MAX_PATH] = {};
            if (WideCharToMultiByte(CP_ACP, 0, argv[++i], -1, path, sizeof(path), NULL, NULL)) {
                autoplay.savePath = path;
            }
        } else if (wcscmp(argv[i], L"-checkpoint") == 0 && i + 1 < argc) {
            autoplay.checkpointInterval = std::max(0, _wtoi(argv[++i]));
        } else if (wcscmp(argv[i], L"-defenseexperiment") == 0) {
            autoplay.defenseExperiment = true;
        } else if (wcscmp(argv[i], L"-journal") == 0 && i + 1 < argc) {
            char path[MAX_PATH] = {};
            if (WideCharToMultiByte(CP_ACP, 0, argv[++i], -1, path, sizeof(path), NULL, NULL)) {
                autoplay.journalPath = path;
            }
        } else if (wcscmp(argv[i], L"-set") == 0 && i + 1 < argc) {
            // overrides one thinker.ini option for this run: -set name=value
            char setting[INI_MAX_LINE] = {};
            if (WideCharToMultiByte(CP_ACP, 0, argv[++i], -1, setting, sizeof(setting), NULL, NULL)) {
                autoplay.overrides.push_back(setting);
                char* separator = strchr(setting, '=');
                if (separator) {
                    *separator = 0;
                    option_handler(cf, "thinker", setting, separator + 1);
                }
            }
        } else if (strlen(buf)) {
            if (is_save_file(buf) && FileExists(buf)) {
                startup_load_path = buf;
            }
        }
    }
    LocalFree(argv);
    return 1;
}

bool FileExists(const char* path) {
    DWORD attrs = GetFileAttributesA(path);
    return (attrs != INVALID_FILE_ATTRIBUTES) && !(attrs & FILE_ATTRIBUTE_DIRECTORY);
}

void exit_fail(int32_t addr) {
    char buf[512];
    snprintf(buf, sizeof(buf),
        "Error while patching address %08X in the game binary.\n"
        "This mod requires Alien Crossfire v2.0 terranx.exe in the same folder.", addr);
    MessageBoxA(0, buf, MOD_VERSION, MB_OK | MB_ICONSTOP);
    exit(EXIT_FAILURE);
}

void exit_fail() {
    exit(EXIT_FAILURE);
}

DLL_EXPORT DWORD ThinkerModule() {
    return 0;
}

/*
Stops Windows from bitmap-stretching the whole (non-DPI-aware) game window when the
display is scaled above 100%. That stretch is what makes every font look jaggy/blurry
regardless of the typeface chosen, since it resamples already-rendered pixels rather
than letting GDI rasterize text at the true output size.
Resolved dynamically since DPI_AWARENESS_CONTEXT_UNAWARE_GDISCALED requires Windows 10
1703+; older systems fall back to the plain system-DPI-aware API (Vista+), which still
avoids the stretch but at only one DPI reference point instead of matching it live.
*/
static void set_dpi_awareness() {
    HMODULE user32 = GetModuleHandleA("user32.dll");
    if (!user32) {
        return;
    }
    typedef BOOL (WINAPI *PFN_SetProcessDpiAwarenessContext)(HANDLE);
    PFN_SetProcessDpiAwarenessContext pSetProcessDpiAwarenessContext =
        (PFN_SetProcessDpiAwarenessContext)GetProcAddress(user32, "SetProcessDpiAwarenessContext");
    if (pSetProcessDpiAwarenessContext) {
        const HANDLE DPI_AWARENESS_CONTEXT_UNAWARE_GDISCALED = (HANDLE)(-5);
        if (pSetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_UNAWARE_GDISCALED)) {
            return;
        }
    }
    typedef BOOL (WINAPI *PFN_SetProcessDPIAware)(void);
    PFN_SetProcessDPIAware pSetProcessDPIAware =
        (PFN_SetProcessDPIAware)GetProcAddress(user32, "SetProcessDPIAware");
    if (pSetProcessDPIAware) {
        pSetProcessDPIAware();
    }
}

/*
Registers (or unregisters) every .ttf file that ships next to the exe as a private,
process-only font, so bundled fonts (e.g. datalinks_text_font/datalinks_menu_font)
work for every player without a separate Windows font installation step. FR_PRIVATE
fonts are invisible to other processes and would be dropped automatically on exit
anyway, but detach explicitly for symmetry.
*/
static void register_bundled_fonts(bool add) {
    char exePath[MAX_PATH];
    DWORD len = GetModuleFileNameA(NULL, exePath, sizeof(exePath));
    if (len == 0 || len >= sizeof(exePath)) {
        return;
    }
    char* lastSlash = strrchr(exePath, '\\');
    if (!lastSlash) {
        return;
    }
    *(lastSlash + 1) = '\0';

    char searchPattern[MAX_PATH];
    snprintf(searchPattern, sizeof(searchPattern), "%s*.ttf", exePath);

    WIN32_FIND_DATAA findData;
    HANDLE hFind = FindFirstFileA(searchPattern, &findData);
    if (hFind == INVALID_HANDLE_VALUE) {
        return;
    }
    do {
        char fontPath[MAX_PATH];
        snprintf(fontPath, sizeof(fontPath), "%s%s", exePath, findData.cFileName);
        if (add) {
            AddFontResourceExA(fontPath, FR_PRIVATE, 0);
        } else {
            RemoveFontResourceExA(fontPath, FR_PRIVATE, 0);
        }
    } while (FindNextFileA(hFind, &findData));
    FindClose(hFind);
}

DLL_EXPORT BOOL APIENTRY DllMain(HINSTANCE UNUSED(hinstDLL), DWORD fdwReason, LPVOID UNUSED(lpvReserved)) {
    switch (fdwReason) {
        case DLL_PROCESS_ATTACH:
            set_dpi_awareness();
            register_bundled_fonts(true);
            if (DEBUG && !(debug_log = fopen("debug.txt", "w"))) {
                MessageBoxA(0, "Error while opening debug.txt file.",
                    MOD_VERSION, MB_OK | MB_ICONSTOP);
                exit_fail();
            }
            if (ini_parse("thinker.ini", option_handler, &conf) < 0) {
                MessageBoxA(0, "Error while opening thinker.ini file.",
                    MOD_VERSION, MB_OK | MB_ICONSTOP);
                exit_fail();
            }
            if (FileExists("thinker_user.ini")
            && ini_parse("thinker_user.ini", option_handler, &conf) < 0) {
                MessageBoxA(0, "Error while opening thinker_user.ini file.",
                    MOD_VERSION, MB_OK | MB_ICONSTOP);
                exit_fail();
            }
            if (!cmd_parse(&conf) || !patch_setup(&conf)) {
                MessageBoxA(0, "Error while loading the game.",
                    MOD_VERSION, MB_OK | MB_ICONSTOP);
                exit_fail();
            }
            *EngineVersion = MOD_VERSION;
            *EngineDate = MOD_DATE;
            setup_random();
            flushlog();
            break;

        case DLL_PROCESS_DETACH:
            register_bundled_fonts(false);
            if (debug_log) {
                fclose(debug_log);
            }
            break;

        case DLL_THREAD_ATTACH:
            break;

        case DLL_THREAD_DETACH:
            break;
    }
    return TRUE;
}



