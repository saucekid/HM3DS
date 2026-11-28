"""Built-in GML constants and built-in variable names (GameMaker Studio 1.4)."""
import math

CONSTANTS = {
    "true": 1, "false": 0, "pi": math.pi,
    "self": -1, "other": -2, "all": -3, "noone": -4, "global": -5,
    # colours (BGR)
    "c_aqua": 16776960, "c_black": 0, "c_blue": 16711680, "c_dkgray": 4210752, "c_fuchsia": 16711935,
    "c_gray": 8421504, "c_green": 32768, "c_lime": 65280, "c_ltgray": 12632256, "c_maroon": 128,
    "c_navy": 8388608, "c_olive": 32896, "c_orange": 4235519, "c_purple": 8388736, "c_red": 255,
    "c_silver": 12632256, "c_teal": 8421376, "c_white": 16777215, "c_yellow": 65535,
    # keys
    "vk_nokey": 0, "vk_anykey": 1, "vk_backspace": 8, "vk_tab": 9, "vk_enter": 13, "vk_return": 13,
    "vk_shift": 16, "vk_control": 17, "vk_alt": 18, "vk_pause": 19, "vk_escape": 27, "vk_space": 32,
    "vk_pageup": 33, "vk_pagedown": 34, "vk_end": 35, "vk_home": 36, "vk_left": 37, "vk_up": 38,
    "vk_right": 39, "vk_down": 40, "vk_printscreen": 44, "vk_insert": 45, "vk_delete": 46,
    "vk_multiply": 106, "vk_add": 107, "vk_subtract": 109, "vk_decimal": 110, "vk_divide": 111,
    "vk_lshift": 160, "vk_rshift": 161, "vk_lcontrol": 162, "vk_rcontrol": 163, "vk_lalt": 164, "vk_ralt": 165,
    **{f"vk_f{i}": 111 + i for i in range(1, 13)},
    **{f"vk_numpad{i}": 96 + i for i in range(10)},
    # mouse
    "mb_any": -1, "mb_none": 0, "mb_left": 1, "mb_right": 2, "mb_middle": 3,
    # blend modes
    "bm_normal": 0, "bm_add": 1, "bm_max": 2, "bm_subtract": 3,
    "bm_zero": 1, "bm_one": 2, "bm_src_colour": 3, "bm_src_color": 3, "bm_inv_src_colour": 4,
    "bm_inv_src_color": 4, "bm_src_alpha": 5, "bm_inv_src_alpha": 6, "bm_dest_alpha": 7,
    "bm_inv_dest_alpha": 8, "bm_dest_colour": 9, "bm_dest_color": 9, "bm_inv_dest_colour": 10,
    "bm_inv_dest_color": 10, "bm_src_alpha_sat": 11,
    # text alignment
    "fa_left": 0, "fa_center": 1, "fa_right": 2, "fa_top": 0, "fa_middle": 1, "fa_bottom": 2,
    # events
    "ev_create": 0, "ev_destroy": 1, "ev_alarm": 2, "ev_step": 3, "ev_collision": 4, "ev_keyboard": 5,
    "ev_mouse": 6, "ev_other": 7, "ev_draw": 8, "ev_keypress": 9, "ev_keyrelease": 10,
    "ev_step_normal": 0, "ev_step_begin": 1, "ev_step_end": 2,
    "ev_outside": 0, "ev_boundary": 1, "ev_game_start": 2, "ev_game_end": 3, "ev_room_start": 4,
    "ev_room_end": 5, "ev_animation_end": 7, "ev_gui": 64,
    # mouse event numbers (GM 1.4)
    "ev_left_button": 0, "ev_right_button": 1, "ev_middle_button": 2, "ev_no_button": 3,
    "ev_left_press": 4, "ev_right_press": 5, "ev_middle_press": 6,
    "ev_left_release": 7, "ev_right_release": 8, "ev_middle_release": 9,
    "ev_mouse_enter": 10, "ev_mouse_leave": 11,
    "ev_global_left_button": 50, "ev_global_right_button": 51, "ev_global_middle_button": 52,
    "ev_global_left_press": 53, "ev_global_right_press": 54, "ev_global_middle_press": 55,
    "ev_global_left_release": 56, "ev_global_right_release": 57, "ev_global_middle_release": 58,
    **{f"ev_user{i}": 10 + i for i in range(16)},
    # primitives
    "pr_pointlist": 1, "pr_linelist": 2, "pr_linestrip": 3, "pr_trianglelist": 4, "pr_trianglestrip": 5,
    "pr_trianglefan": 6,
    # misc
    "ty_real": 0, "ty_string": 1, "os_windows": 0, "cr_none": -1, "cr_default": 0,
    "audio_falloff_none": 0, "audio_falloff_inverse_distance": 1, "audio_falloff_inverse_distance_clamped": 2,
    "audio_falloff_linear_distance": 3, "audio_falloff_linear_distance_clamped": 4,
    "audio_falloff_exponent_distance": 5, "audio_falloff_exponent_distance_clamped": 6,
}

# Per-instance built-in variables (handled natively by the runtime, ids 0..N-1).
BUILTIN_INSTANCE = [
    "x", "y", "xprevious", "yprevious", "xstart", "ystart", "hspeed", "vspeed", "speed", "direction",
    "friction", "gravity", "gravity_direction", "sprite_index", "image_index", "image_speed",
    "image_xscale", "image_yscale", "image_angle", "image_alpha", "image_blend", "image_number",
    "sprite_width", "sprite_height", "sprite_xoffset", "sprite_yoffset", "mask_index", "depth",
    "visible", "solid", "persistent", "object_index", "id", "alarm",
    "bbox_left", "bbox_right", "bbox_top", "bbox_bottom",
    "path_index", "path_position", "path_speed", "path_endaction", "path_scale", "path_orientation",
    "timeline_index", "timeline_position", "timeline_speed", "timeline_running",
]

# Global built-in variables (live on the global pseudo-instance with reserved ids).
BUILTIN_GLOBAL = [
    "room", "room_width", "room_height", "room_speed", "room_persistent", "room_caption",
    "room_first", "room_last",
    "view_enabled", "view_current", "view_visible", "view_xview", "view_yview", "view_wview", "view_hview",
    "view_xport", "view_yport", "view_wport", "view_hport", "view_angle", "view_object",
    "view_hborder", "view_vborder", "view_hspeed", "view_vspeed",
    "mouse_x", "mouse_y", "mouse_button", "mouse_lastbutton",
    "keyboard_key", "keyboard_lastkey", "keyboard_lastchar", "keyboard_string",
    "fps", "fps_real", "current_time", "delta_time", "instance_count", "score", "health", "lives",
    "working_directory", "program_directory", "temp_directory", "game_id", "os_type", "debug_mode",
    "background_color", "background_colour", "background_showcolor", "background_showcolour",
    "background_visible", "background_index", "background_x", "background_y", "background_alpha",
    "background_blend", "background_hspeed", "background_vspeed", "background_htiled", "background_vtiled",
    "background_xscale", "background_yscale", "background_foreground",
    "cursor_sprite", "transition_kind", "transition_steps", "error_occurred", "error_last",
    "current_year", "current_month", "current_day", "current_hour", "current_minute", "current_second",
    "current_weekday", "secure_mode", "show_score", "show_health", "show_lives", "caption_score",
]

GLOBAL_ARRAYS = {
    "view_visible", "view_xview", "view_yview", "view_wview", "view_hview", "view_xport", "view_yport",
    "view_wport", "view_hport", "view_angle", "view_object", "view_hborder", "view_vborder", "view_hspeed",
    "view_vspeed", "background_visible", "background_index", "background_x", "background_y",
    "background_alpha", "background_blend", "background_hspeed", "background_vspeed", "background_htiled",
    "background_vtiled", "background_xscale", "background_yscale", "background_foreground",
}
