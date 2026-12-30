#!/usr/bin/env python3
"""Check Vita3K window screenshots and driving metrics of samples/fuel_ingame.

usage: check_fuel_ingame.py PROGRAM.log OUTDIR
exit 0 = all INGAME PROBE/UI_REGION, INGAME VIEW, and INGAME METRIC checks pass; 1 = mismatch; 2 = cannot check.

Expects window-only screenshots in OUTDIR:
  screenshot_menu_3d.png
  screenshot_drive_start.png
  screenshot_drive_active.png
"""
import os
import re
import sys

try:
    from PIL import Image
except ImportError:
    print("Pillow missing; cannot check")
    sys.exit(2)

W, H = 960, 544
PHASES = ("menu_3d", "drive_start", "drive_active")

PATTERNS = {
    "red":     ("hi", "lo", "lo"),
    "green":   ("lo", "hi", "lo"),
    "blue":    ("lo", "lo", "hi"),
    "cyan":    ("lo", "hi", "hi"),
    "magenta": ("hi", "lo", "hi"),
    "yellow":  ("hi", "hi", "lo"),
    "white":   ("hi", "hi", "hi"),
}


def match_color(px, want):
    if want in ("clear", "grey"):
        return all(20 <= c < 120 for c in px)
    if want == "black":
        return all(c < 28 for c in px)
    pat = PATTERNS.get(want)
    if pat is None:
        raise ValueError(f"unknown colour class {want!r}")
    return all((c > 195) if w == "hi" else (c < 165) for c, w in zip(px, pat))


def region_stats(im, top, x0, y0, x1, y1, step=3):
    x0 = max(4, min(W - 5, x0))
    x1 = max(x0 + 4, min(W - 4, x1))
    y0 = max(4, min(H - 5, y0))
    y1 = max(y0 + 4, min(H - 4, y1))
    lum = []
    buckets = set()
    for y in range(y0, y1, step):
        for x in range(x0, x1, step):
            r, g, b = im.getpixel((x, top + y))
            lum.append(0.299 * r + 0.587 * g + 0.114 * b)
            buckets.add((r >> 4, g >> 4, b >> 4))
    if not lum:
        return 0.0, 0
    mean = sum(lum) / len(lum)
    std = (sum((v - mean) ** 2 for v in lum) / len(lum)) ** 0.5
    return std, len(buckets)


def mean_abs_diff(im_a, top_a, im_b, top_b, x0, y0, x1, y1, step=4):
    diffs = []
    for y in range(y0, y1, step):
        for x in range(x0, x1, step):
            ra, ga, ba = im_a.getpixel((x, top_a + y))
            rb, gb, bb = im_b.getpixel((x, top_b + y))
            diffs.append((abs(ra - rb) + abs(ga - gb) + abs(ba - bb)) / 3.0)
    return (sum(diffs) / len(diffs)) if diffs else 0.0


def main():
    if len(sys.argv) != 3:
        print(__doc__)
        return 2
    log_path, out_dir = sys.argv[1], sys.argv[2]

    probes = []
    ui_regions = []
    views = []
    metrics = {}
    shader_builds = []  # (translate failed, compile failed) of each shader build summary
    shader_misses = 0  # programs compiled after the start-up build

    try:
        with open(log_path, errors="replace") as f:
            for line in f:
                if "shader MISS " in line:
                    shader_misses += 1
                    print("  " + line.strip())
                    continue
                ms = re.search(r"shader build: phase \d+ complete.*translate failed (\d+), compile failed (\d+)", line)
                if ms:
                    shader_builds.append((int(ms.group(1)), int(ms.group(2))))
                    continue
                mp = re.search(r"INGAME PROBE (\S+) (-?\d+) (-?\d+) (\S+) (.*)$", line)
                if mp:
                    probes.append((mp.group(1), int(mp.group(2)), int(mp.group(3)), mp.group(4), mp.group(5).strip()))
                    continue
                mu = re.search(
                    r"INGAME UI_REGION (\S+) (\S+) (-?\d+) (-?\d+) (-?\d+) (-?\d+) ([0-9.]+) (-?\d+)", line
                )
                if mu:
                    ui_regions.append((
                        mu.group(1), mu.group(2),
                        int(mu.group(3)), int(mu.group(4)), int(mu.group(5)), int(mu.group(6)),
                        float(mu.group(7)), int(mu.group(8)),
                    ))
                    continue
                mv = re.search(r"INGAME VIEW (\S+) (\S+) (-?\d+) (-?\d+) (-?\d+) (-?\d+)", line)
                if mv:
                    views.append((mv.group(1), mv.group(2), int(mv.group(3)), int(mv.group(4)),
                                  int(mv.group(5)), int(mv.group(6))))
                    continue
                mm = re.search(r"INGAME METRIC (.*)$", line)
                if mm:
                    for kv in mm.group(1).split():
                        if "=" in kv:
                            k, v = kv.split("=", 1)
                            try:
                                metrics[k] = float(v)
                            except ValueError:
                                pass
    except OSError as e:
        print(f"cannot open log ({e})")
        return 2

    if (not probes and not ui_regions) or not views or not metrics:
        print(f"missing probes/ui_regions ({len(probes)}/{len(ui_regions)}), views ({len(views)}), or metrics ({len(metrics)})")
        return 2

    shots = {}
    for ph in PHASES:
        sp = os.path.join(out_dir, f"screenshot_{ph}.png")
        try:
            im = Image.open(sp).convert("RGB")
        except OSError as e:
            print(f"cannot open {sp} ({e})")
            return 2
        if im.width == 2 * W and im.height >= 2 * H:
            im = im.crop((0, im.height - 2 * H, 2 * W, im.height)).resize((W, H), Image.NEAREST)
        if im.width != W or im.height < H:
            print(f"{sp}: unexpected size {im.size}")
            return 2
        shots[ph] = (im, im.height - H)

    bad = 0
    total = 0

    # 1. Exact legacy UI / HUD colour probes (if emitted).
    for ph, x, y, want, label in probes:
        total += 1
        if ph not in shots or not (0 <= x < W and 0 <= y < H):
            print(f"  [{ph}] {label:32s} ({x},{y}) invalid -> MISMATCH")
            bad += 1
            continue
        im, top = shots[ph]
        px = im.getpixel((x, top + y))
        ok = match_color(px, want)
        bad += not ok
        print(f"  [{ph:12s}] {label:28s} ({x:3d},{y:3d}) want {want:7s} got {px} -> {'ok' if ok else 'MISMATCH'}")

    # 1b. Structural non-neon textured UI/HUD region checks (INGAME UI_REGION).
    for ph, label, x0, y0, x1, y1, min_std, min_buckets in ui_regions:
        total += 1
        if ph not in shots or x1 <= x0 or y1 <= y0:
            print(f"  [{ph:12s}] ui_region {label:16s} [{x0},{y0}..{x1},{y1}] invalid -> MISMATCH")
            bad += 1
            continue
        im, top = shots[ph]
        std, nbuckets = region_stats(im, top, x0, y0, x1, y1)
        ok = (std >= min_std) and (nbuckets >= min_buckets)
        bad += not ok
        print(f"  [{ph:12s}] ui_region {label:16s} [{x0},{y0}..{x1},{y1}] "
              f"std={std:5.2f}>={min_std:4.1f} buckets={nbuckets:3d}>={min_buckets:2d} -> "
              f"{'ok' if ok else 'MISMATCH'}")

    # 2. 3D region diversity & shading checks (vehicle silhouette, skybox, 3D terrain/road).
    for ph, kind, x0, y0, x1, y1 in views:
        total += 1
        im, top = shots[ph]
        std, nbuckets = region_stats(im, top, x0, y0, x1, y1)
        min_buckets = 3 if kind == "sky" else 6
        min_std = 2.0 if kind == "sky" else 6.0
        ok = (nbuckets >= min_buckets) and (std >= min_std)
        bad += not ok
        print(f"  [{ph:12s}] 3D view {kind:8s} [{x0},{y0}..{x1},{y1}] std={std:5.2f} buckets={nbuckets:3d} -> "
              f"{'ok' if ok else 'MISMATCH'}")

    # 3. 3D motion check between drive_start and drive_active (proves live driving advances the 3D world!).
    total += 1
    im_s, top_s = shots["drive_start"]
    im_a, top_a = shots["drive_active"]
    world_diff = mean_abs_diff(im_s, top_s, im_a, top_a, 80, 140, 880, 460)
    ok_motion = world_diff >= 4.0
    bad += not ok_motion
    print(f"  [motion      ] drive_start -> drive_active 3D viewport mean pixel delta = {world_diff:.2f} -> "
          f"{'ok' if ok_motion else 'MISMATCH'}")

    # 4. Driving physics, Stage E4b checkpoint/audio, & GXM health metric checks.
    metric_checks = [
        ("peak_kmh",     metrics.get("peak_kmh", 0.0) >= 35.0,     f"peak_kmh={metrics.get('peak_kmh', 0.0):.1f} >= 35.0"),
        ("dist_m",       metrics.get("dist_m", 0.0) >= 35.0,       f"dist_m={metrics.get('dist_m', 0.0):.1f} >= 35.0"),
        ("wheel_spin",   metrics.get("wheel_spin", 0.0) >= 8.0,    f"wheel_spin={metrics.get('wheel_spin', 0.0):.1f} >= 8.0"),
        ("cp_cleared",   metrics.get("cp_cleared", 0.0) >= 1.0,    f"cp_cleared={int(metrics.get('cp_cleared', 0))} >= 1"),
        ("audio_frames", metrics.get("audio_frames", 0.0) >= 4096, f"audio_frames={int(metrics.get('audio_frames', 0))} >= 4096"),
        ("audio_peak",   metrics.get("audio_peak", 0.0) >= 100,    f"audio_peak={int(metrics.get('audio_peak', 0))} >= 100"),
        ("gxm_errors",   metrics.get("gxm_errors", 1.0) == 0.0,    f"gxm_errors={int(metrics.get('gxm_errors', -1))} == 0"),
    ]
    if "e5_events" in metrics:
        metric_checks.extend([
            ("e5_events",         metrics.get("e5_events", 0.0) >= 4.0,          f"e5_events={int(metrics.get('e5_events', 0))} >= 4"),
            ("usa1_recenter",     metrics.get("usa1_recenter", 0.0) >= 1.0,      f"usa1_recenter={int(metrics.get('usa1_recenter', 0))} >= 1"),
            ("weather_particles", metrics.get("weather_particles", 0.0) >= 1.0,  f"weather_particles={int(metrics.get('weather_particles', 0))} >= 1"),
            ("profile_saved",     metrics.get("profile_saved", 0.0) == 1.0,      f"profile_saved={int(metrics.get('profile_saved', 0))} == 1"),
        ])
        print(f"  [e5 info     ] events={int(metrics.get('e5_events', 0))} "
              f"hubs={int(metrics.get('e5_hubs', 0))} "
              f"usa1_recenter={int(metrics.get('usa1_recenter', 0))} "
              f"weather_particles={int(metrics.get('weather_particles', 0))} "
              f"profile_saved={int(metrics.get('profile_saved', 0))} "
              f"stars={int(metrics.get('profile_stars', 0))} "
              f"fuel={int(metrics.get('profile_fuel', 0))}")
    if "e6_veh_specs" in metrics:
        p_rank = int(metrics.get("e6_player_rank", 0))
        t_racers = int(metrics.get("e6_total_racers", 0))
        metric_checks.extend([
            ("e6_veh_specs",       metrics.get("e6_veh_specs", 0.0) >= 80.0,       f"e6_veh_specs={int(metrics.get('e6_veh_specs', 0))} >= 80"),
            ("e6_ai_racers",       metrics.get("e6_ai_racers", 0.0) >= 1.0,        f"e6_ai_racers={int(metrics.get('e6_ai_racers', 0))} >= 1"),
            ("e6_ai_drawn",        metrics.get("e6_ai_drawn", 0.0) >= 1.0,         f"e6_ai_drawn={int(metrics.get('e6_ai_drawn', 0))} >= 1"),
            ("e6_player_rank",     1 <= p_rank <= t_racers and t_racers >= 2,      f"e6_rank={p_rank}/{t_racers} valid"),
            ("e6_hub_traffic",     metrics.get("e6_hub_traffic", 0.0) >= 1.0,      f"e6_hub_traffic={int(metrics.get('e6_hub_traffic', 0))} >= 1"),
            ("e6_world_colliders", metrics.get("e6_world_colliders", 0.0) >= 1.0,  f"e6_world_colliders={int(metrics.get('e6_world_colliders', 0))} >= 1"),
            ("e6_veh_collisions",  metrics.get("e6_veh_collisions", 0.0) >= 1.0,   f"e6_veh_collisions={int(metrics.get('e6_veh_collisions', 0))} >= 1"),
        ])
        print(f"  [e6 info     ] veh_specs={int(metrics.get('e6_veh_specs', 0))} "
              f"colors={int(metrics.get('e6_veh_colors', 0))} "
              f"ai_racers={int(metrics.get('e6_ai_racers', 0))} "
              f"ai_drawn={int(metrics.get('e6_ai_drawn', 0))} "
              f"rank={p_rank}/{t_racers} "
              f"hub_traffic={int(metrics.get('e6_hub_traffic', 0))} "
              f"world_colliders={int(metrics.get('e6_world_colliders', 0))} "
              f"veh_collisions={int(metrics.get('e6_veh_collisions', 0))}")
    if "shared_mats" in metrics:
        print(f"  [e4b info    ] shared_mats={int(metrics.get('shared_mats', 0))} "
              f"usa1_streamed={int(metrics.get('usa1_streamed', 0))} "
              f"usa1_courses={int(metrics.get('usa1_courses', 0))} "
              f"emd_courses={int(metrics.get('emd_courses', 0))} "
              f"rtc_seqs={int(metrics.get('rtc_seqs', 0))}")
    if any(k in metrics for k in ("nav3d_chevrons", "postfx_passes")):
        if "nav3d_chevrons" in metrics:
            # The route of the small map. The 3D arrows depend on how far the next gate is: tests/gps_route_test.cpp.
            points = metrics.get("nav_route_points", 0.0)
            metric_checks.append(("nav_route_points", points >= 2.0, f"nav_route_points={int(points)} >= 2"))
        if "postfx_passes" in metrics:
            metric_checks.append(("postfx_passes", metrics["postfx_passes"] >= 1.0,
                                  f"postfx_passes={int(metrics['postfx_passes'])} >= 1"))
        print(f"  [e7 info     ] nav3d_chevrons={int(metrics.get('nav3d_chevrons', -1))} "
              f"postfx_passes={int(metrics.get('postfx_passes', -1))}")
    if "e8_pilots_drawn" in metrics:
        metric_checks.extend([
            ("e8_pilots_drawn",      metrics.get("e8_pilots_drawn", 0.0) >= 1.0,
             f"e8_pilots_drawn={int(metrics.get('e8_pilots_drawn', 0))} >= 1"),
            ("e8_pilot_submeshes",   metrics.get("e8_pilot_submeshes", 0.0) >= 3.0,
             f"e8_pilot_submeshes={int(metrics.get('e8_pilot_submeshes', 0))} >= 3"),
            ("e8_veh_categories",    metrics.get("e8_veh_categories", 0.0) >= 6.0,
             f"e8_veh_categories={int(metrics.get('e8_veh_categories', 0))} >= 6"),
            ("e8_env_cubemap",       metrics.get("e8_env_cubemap", 0.0) == 1.0,
             f"e8_env_cubemap={int(metrics.get('e8_env_cubemap', 0))} == 1"),
            ("e8_challenge_courses", metrics.get("e8_challenge_courses", 0.0) >= 190.0,
             f"e8_challenge_courses={int(metrics.get('e8_challenge_courses', 0))} >= 190"),
            ("e8_stunt_jumps",       metrics.get("e8_stunt_jumps", 0.0) >= 1.0,
             f"e8_stunt_jumps={int(metrics.get('e8_stunt_jumps', 0))} >= 1"),
            ("e8_helico_draws",      metrics.get("e8_helico_draws", 0.0) >= 1.0,
             f"e8_helico_draws={int(metrics.get('e8_helico_draws', 0))} >= 1"),
            ("e8_mode_rules",        metrics.get("e8_mode_rules", 0.0) >= 3.0,
             f"e8_mode_rules={int(metrics.get('e8_mode_rules', 0))} >= 3"),
        ])
        print(f"  [e8 info     ] pilots={int(metrics.get('e8_pilots_drawn', 0))} "
              f"pilot_subs={int(metrics.get('e8_pilot_submeshes', 0))} "
              f"veh_cats={int(metrics.get('e8_veh_categories', 0))} "
              f"env_cube={int(metrics.get('e8_env_cubemap', 0))} "
              f"challenges={int(metrics.get('e8_challenge_courses', 0))} "
              f"stunt_jumps={int(metrics.get('e8_stunt_jumps', 0))} "
              f"helico_draws={int(metrics.get('e8_helico_draws', 0))} "
              f"mode_rules={int(metrics.get('e8_mode_rules', 0))}")
    if "e9_trtext" in metrics:
        metric_checks.extend([
            ("e9_trtext",          metrics.get("e9_trtext", 0.0) >= 3000.0,
             f"e9_trtext={int(metrics.get('e9_trtext', 0))} >= 3000"),
            ("e9_ui_icons",        metrics.get("e9_ui_icons", 0.0) >= 8.0,
             f"e9_ui_icons={int(metrics.get('e9_ui_icons', 0))} >= 8"),
            ("e9_menu_tabs",       metrics.get("e9_menu_tabs", 0.0) >= 6.0,
             f"e9_menu_tabs={int(metrics.get('e9_menu_tabs', 0))} >= 6"),
            ("menu_views",         metrics.get("menu_views", 0.0) >= 41.0,
             f"menu_views={int(metrics.get('menu_views', 0))} >= 41"),
            ("menu_missing",       metrics.get("menu_missing", 1.0) == 0.0,
             f"menu_missing={int(metrics.get('menu_missing', -1))} == 0"),
            ("menu_stage_draws",   metrics.get("menu_stage_draws", 0.0) >= 1.0,
             f"menu_stage_draws={int(metrics.get('menu_stage_draws', 0))} >= 1"),
            ("veg_plants",         metrics.get("veg_plants", 0.0) >= 500.0,
             f"veg_plants={int(metrics.get('veg_plants', 0))} >= 500"),
            ("veg_draws",          metrics.get("veg_draws", 0.0) >= 5.0,
             f"veg_draws={int(metrics.get('veg_draws', 0))} >= 5"),
            ("props",              metrics.get("props", 0.0) >= 5.0,
             f"props={int(metrics.get('props', 0))} >= 5"),
            ("props_draws",        metrics.get("props_draws", 0.0) >= 1.0,
             f"props_draws={int(metrics.get('props_draws', 0))} >= 1"),
            ("e9_lod1_veh",        metrics.get("e9_lod1_veh", 0.0) == 1.0,
             f"e9_lod1_veh={int(metrics.get('e9_lod1_veh', 0))} == 1"),
            ("e9_bonus_vehs",      metrics.get("e9_bonus_vehs", 0.0) >= 1.0,
             f"e9_bonus_vehs={int(metrics.get('e9_bonus_vehs', 0))} >= 1"),
        ])
        print(f"  [e9 info     ] trtext={int(metrics.get('e9_trtext', 0))} "
              f"ui_icons={int(metrics.get('e9_ui_icons', 0))} "
              f"menu_tabs={int(metrics.get('e9_menu_tabs', 0))} "
              f"props={int(metrics.get('props', 0))} "
              f"props_parts={int(metrics.get('props_parts', 0))} "
              f"props_draws={int(metrics.get('props_draws', 0))} "
              f"props_tris={int(metrics.get('props_tris', 0))} "
              f"props_mesh_kb={int(metrics.get('props_mesh_kb', 0))} "
              f"lod1_veh={int(metrics.get('e9_lod1_veh', 0))} "
              f"bonus_vehs={int(metrics.get('e9_bonus_vehs', 0))}")
    if "r1_playable_vehs" in metrics:
        metric_checks.extend([
            ("r1_playable_vehs",  metrics.get("r1_playable_vehs", 0.0) >= 72.0,
             f"r1_playable_vehs={int(metrics.get('r1_playable_vehs', 0))} >= 72"),
            ("r1_hub_spawns",     metrics.get("r1_hub_spawns", 0.0) >= 19.0,
             f"r1_hub_spawns={int(metrics.get('r1_hub_spawns', 0))} >= 19"),
            ("r1_hud_sprites",    metrics.get("r1_hud_sprites", 0.0) >= 10.0,
             f"r1_hud_sprites={int(metrics.get('r1_hud_sprites', 0))} >= 10"),
            ("r1_water_draws",    metrics.get("r1_water_draws", 0.0) >= 1.0,
             f"r1_water_draws={int(metrics.get('r1_water_draws', 0))} >= 1"),
            ("r1_subarch_tex",    metrics.get("r1_subarch_tex", 0.0) >= 60.0,
             f"r1_subarch_tex={int(metrics.get('r1_subarch_tex', 0))} >= 60"),
            ("r1_trophies_def",   metrics.get("r1_trophies_def", 0.0) >= 40.0,
             f"r1_trophies_def={int(metrics.get('r1_trophies_def', 0))} >= 40"),
            ("r1_doppler_zones",  metrics.get("r1_doppler_zones", 0.0) >= 57.0,
             f"r1_doppler_zones={int(metrics.get('r1_doppler_zones', 0))} >= 57"),
            ("r1_rtc_cutscenes",  metrics.get("r1_rtc_cutscenes", 0.0) >= 1.0,
             f"r1_rtc_cutscenes={int(metrics.get('r1_rtc_cutscenes', 0))} >= 1"),
        ])
        print(f"  [r1 info     ] playable_vehs={int(metrics.get('r1_playable_vehs', 0))} "
              f"hub_spawns={int(metrics.get('r1_hub_spawns', 0))} "
              f"hud_sprites={int(metrics.get('r1_hud_sprites', 0))} "
              f"water_draws={int(metrics.get('r1_water_draws', 0))} "
              f"subarch_tex={int(metrics.get('r1_subarch_tex', 0))} "
              f"trophies_def={int(metrics.get('r1_trophies_def', 0))} "
              f"doppler_zones={int(metrics.get('r1_doppler_zones', 0))} "
              f"rtc_cutscenes={int(metrics.get('r1_rtc_cutscenes', 0))}")
    if "r2_shadow_draws" in metrics:
        metric_checks.extend([
            ("r2_shadow_draws",   metrics.get("r2_shadow_draws", 0.0) >= 1.0,
             f"r2_shadow_draws={int(metrics.get('r2_shadow_draws', 0))} >= 1"),
            ("r2_skid_draws",     metrics.get("r2_skid_draws", 0.0) >= 1.0,
             f"r2_skid_draws={int(metrics.get('r2_skid_draws', 0))} >= 1"),
            ("r2_screen_fx",      metrics.get("r2_screen_fx", 0.0) >= 1.0,
             f"r2_screen_fx={int(metrics.get('r2_screen_fx', 0))} >= 1"),
            ("r2_disaster_draws", metrics.get("r2_disaster_draws", 0.0) >= 1.0,
             f"r2_disaster_draws={int(metrics.get('r2_disaster_draws', 0))} >= 1"),
            ("r2_fuel_barrels",   metrics.get("r2_fuel_barrels", 0.0) >= 1.0,
             f"r2_fuel_barrels={int(metrics.get('r2_fuel_barrels', 0))} >= 1"),
            ("r2_livery_wrecks",  metrics.get("r2_livery_wrecks", 0.0) >= 1.0,
             f"r2_livery_wrecks={int(metrics.get('r2_livery_wrecks', 0))} >= 1"),
            ("r2_editor_gates",   metrics.get("r2_editor_gates", 0.0) >= 3.0,
             f"r2_editor_gates={int(metrics.get('r2_editor_gates', 0))} >= 3"),
        ])
        print(f"  [r2 info     ] shadow_draws={int(metrics.get('r2_shadow_draws', 0))} "
              f"skid_draws={int(metrics.get('r2_skid_draws', 0))} "
              f"screen_fx={int(metrics.get('r2_screen_fx', 0))} "
              f"disaster_draws={int(metrics.get('r2_disaster_draws', 0))} "
              f"fuel_barrels={int(metrics.get('r2_fuel_barrels', 0))} "
              f"livery_wrecks={int(metrics.get('r2_livery_wrecks', 0))} "
              f"editor_gates={int(metrics.get('r2_editor_gates', 0))}")
    if "world_billboards" in metrics:
        metric_checks.append(("world_billboards", metrics["world_billboards"] >= 1.0,
                              f"world_billboards={int(metrics['world_billboards'])} >= 1"))
    # A program that failed to compile is only skipped at draw time, and the cache keeps the verdict, so later runs
    # report nothing but this count.
    translate_failed = max((t for t, _ in shader_builds), default=-1)
    compile_failed = max((c for _, c in shader_builds), default=-1)
    metric_checks.append(("shaders", translate_failed == 0 and compile_failed == 0,
                          f"shader translate/compile failed={translate_failed}/{compile_failed} == 0/0"))
    # On the console each of these is a freeze of a second or more.
    metric_checks.append(("shader_misses", shader_misses == 0,
                          f"shader_misses={shader_misses} == 0 (else tools/prebuild_shaders.sh, -l for the emulator mode)"))

    for name, ok, desc in metric_checks:
        total += 1
        bad += not ok
        print(f"  [metric      ] {desc:36s} -> {'ok' if ok else 'MISMATCH'}")

    print(f"{total - bad}/{total} ingame checks pass")
    print("PASS" if not bad else f"FAIL: {bad} check(s) failed")
    return 1 if bad else 0


sys.exit(main())
