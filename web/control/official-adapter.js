'use strict';
(() => {
  const moduleOrdinal = {
    'auto-clicker':7,'aim-assist':5,'triggerbot':2,'hit-select':44,'reach':32,'velocity':38,'backtrack':11,
    'lag-range':17,'sprint-reset':1,'misplace':27,'hud':25,'name-tags':29,'outlines':24,'trajectories':42,
    'block-esp':12,'radar':40,'freelook':21,'target-indicator':43,'chat':4,'player-esp':31,'chams':14,
    'fireballs':20,'item-esp':23,'bed-plates':41,'tracers':3,'bridge-assist':13,'strafe':36,'timer':37,
    'fake-lag':16,'sprint':35,'anti-bot':6,'chest-stealer':15,'fast-place':19,'block-in':39,'auto-soup':9,
    'macros':26,'auto-item':8,'right-clicker':34,'fast-break':18,'refill':33,'auto-totem':10,'friends':22,
    'options':28,'teams':0
  };
  const keyFields = {
    'freelook':'freelook.virtual_key','chat':'chat.hotkey','auto-soup':'auto_soup.virtual_key',
    'block-in':'block_in.virtual_key','fake-lag':'fake_lag.virtual_key','timer':'timer.pause_key',
    'strafe':'strafe.activation_key','refill':'refill.trigger_key'
  };
  const aliases = {
    'auto-clicker|Mode':'auto_clicker.mode','auto-clicker|Weapons only':'auto_clicker.weapon_only',
    'auto-clicker|CPS':'auto_clicker.left_rate','auto-clicker|BPS':'auto_clicker.right_rate',
    'triggerbot|Target type':'triggerbot.living_entities','triggerbot|Mode':'triggerbot.use_fixed_legacy_cooldown',
    'triggerbot|Weapons only':'triggerbot.require_held_weapon','triggerbot|Ignore while clicking':'triggerbot.require_manual_attack_idle',
    'triggerbot|Require fall':'triggerbot.require_falling','triggerbot|Auto crit':'triggerbot.wait_for_descent',
    'triggerbot|Cooldown threshold':'triggerbot.minimum_cooldown_percent','triggerbot|Miss chance':'triggerbot.range_extension_percent',
    'reach|Vertical check':'reach.vertical_check','reach|Sprint check':'reach.sprint_check',
    'reach|Min range':'reach.minimum','reach|Max range':'reach.maximum','reach|Combo mode':'reach.combo_mode',
    'reach|Max hits':'reach.max_hits','reach|Backtrack ticks':'reach.backtrack_ticks','reach|Show backtrack':'reach.show_trail',
    'reach|Hitboxes':'reach.hitboxes','reach|Hitbox expand':'reach.hitbox_expand',
    'reach|Backtrack require chase':'reach.require_chase',
    'backtrack|Weapons only':'backtrack.require_weapon','backtrack|Require click':'backtrack.require_recent_attack',
    'backtrack|Delay':'backtrack.hold_millis','backtrack|Min range':'backtrack.minimum_distance','backtrack|Max range':'backtrack.maximum_distance',
    'sprint-reset|Mode':'sprint_reset.mode','sprint-reset|Weapons only':'sprint_reset.require_held_weapon',
    'sprint-reset|Delay':'sprint_reset.delay_millis','sprint-reset|Duration':'sprint_reset.duration_millis',
    'aim-assist|Target type':'aim_assist.target_mode','aim-assist|Target mode':'aim_assist.point_mode',
    'aim-assist|Weapons only':'aim_assist.require_held_item','aim-assist|Require click':'aim_assist.require_attack',
    'aim-assist|Check block break':'aim_assist.pause_on_block_hit','aim-assist|Lock target':'aim_assist.retain_until_attack_release',
    'aim-assist|Target invisibles':'aim_assist.allow_invisible','aim-assist|Disable in range':'aim_assist.minimum_range',
    'aim-assist|Visibility check':'aim_assist.require_line_of_sight','aim-assist|Speed':'aim_assist.horizontal_speed',
    'aim-assist|Vertical speed':'aim_assist.vertical_speed','aim-assist|Range':'aim_assist.range',
    'aim-assist|FOV':'aim_assist.angular_limit','aim-assist|Min FOV':'aim_assist.deadzone_degrees',
    'aim-assist|Target switch delay':'aim_assist.retention_millis',
    'hit-select|Fake swing':'hit_select.animate_swing','hit-select|Delay':'hit_select.hurt_threshold',
    'velocity|Mode':'velocity.mode','velocity|Require target':'velocity.require_nearby','velocity|Require click':'velocity.require_attack',
    'velocity|Require sprint':'velocity.require_sprinting','velocity|Chance':'velocity.chance',
    'velocity|Min horizontal':'velocity.horizontal_min','velocity|Max horizontal':'velocity.horizontal_max',
    'velocity|Min kite':'velocity.away_min','velocity|Max kite':'velocity.away_max',
    'lag-range|Weapons only':'lag_range.require_weapon','lag-range|Delay':'lag_range.delay_millis',
    'misplace|Min range':'misplace.minimum','misplace|Max range':'misplace.maximum',
    'misplace|Disadvantage mode':'misplace.disadvantage_mode',
    'hud|Show version':'hud.show_title_version','hud|Module list':'hud.show_module_list',
    'hud|Module details':'hud.show_module_details','hud|Show binds':'hud.show_module_keys',
    'hud|Notifications':'hud.show_notices','hud|FPS counter':'hud.show_fps',
    'hud|Background':'hud.rounded',
    'name-tags|Remove player tags':'name_tags.hide_excluded',
    'name-tags|Invisibles':'name_tags.show_invisible','name-tags|Override name color':'name_tags.custom_color',
    'name-tags|Health':'name_tags.show_health','name-tags|Distance':'name_tags.show_distance',
    'name-tags|Show armour':'name_tags.show_armor','name-tags|Show held item':'name_tags.show_held',
    'name-tags|Show enchants':'name_tags.show_annotations','name-tags|Transparent':'name_tags.translucent_background',
    'outlines|Glow':'outlines.extended_effect',
    'trajectories|Always show bow':'trajectories.preview_bow','trajectories|Show entity hit':'trajectories.show_entity_hit',
    'trajectories|Show block hit':'trajectories.show_block_hit','trajectories|Show arrows':'trajectories.show_arrows',
    'trajectories|Show fireballs':'trajectories.show_fireballs','trajectories|Show others':'trajectories.show_throwables',
    'trajectories|Indicator type':'trajectories.solid_marker',
    'trajectories|Override visual colors':'trajectories.override_colors',
    'block-esp|Type':'block_esp.scan_mode','block-esp|Style':'block_esp.box_mode',
    'block-esp|Range':'block_esp.chunk_span','hud|Drop shadow':'hud.drop_shadow',
    'fireballs|Radius':'fireballs.distance_adjustment','tracers|Radius':'tracers.distance_adjustment',
    'block-esp|Require air':'block_esp.validate',
    'radar|Target type':'radar.mode','radar|Fireballs':'radar.show_fireballs',
    'freelook|Distance':'freelook.distance','freelook|View clip':'freelook.view_clip',
    'freelook|Restrict pitch':'freelook.clamp_pitch','freelook|Scroll zoom':'freelook.scroll_zoom',
    'target-indicator|Show indicator':'target_indicator.enabled','target-indicator|Type':'target_indicator.mode',
    'target-indicator|Override visual colors':'target_indicator.override_colors',
    'chat|Position':'chat.anchor','chat|Notifications':'chat.show_unread',
    'player-esp|Box':'player_esp.world_boxes',
    'player-esp|Box mode':'player_esp.world_box_mode','player-esp|Health bar':'player_esp.screen_health',
    'player-esp|Show armour':'player_esp.screen_armor','player-esp|Show held item':'player_esp.screen_held',
    'player-esp|Show enchants':'player_esp.screen_annotations','player-esp|Skeleton':'player_esp.skeleton',
    'chams|Through blocks':'chams.polygon_offset','chams|Colored models':'chams.tint',
    'fireballs|Mode':'fireballs.mode','fireballs|Warning text':'fireballs.show_text',
    'item-esp|Mode':'item_esp.box_mode','bed-plates|Show distance':'bed_labels.show_distance',
    'tracers|Mode':'tracers.mode','tracers|Invisibles':'tracers.show_invisible',
    'tracers|Off-screen only':'tracers.hide_onscreen','tracers|Flash in range':'tracers.pulse_nearby',
    'tracers|Distance color':'tracers.color_by_distance',
    'bridge-assist|Mode':'bridge_assist.mode','bridge-assist|Require sneak':'bridge_assist.require_physical_sneak',
    'bridge-assist|Ground check':'bridge_assist.require_on_ground','bridge-assist|Edge offset':'bridge_assist.edge_distance',
    'bridge-assist|Delay ticks':'bridge_assist.release_delay',
    'strafe|Weapons only':'strafe.require_held_weapon','strafe|Require click':'strafe.require_attack',
    'strafe|Combo mode':'strafe.require_recent_hit','strafe|Distance':'strafe.range',
    'strafe|Strafe key':'strafe.activation_key','strafe|Delay':'strafe.interval_ticks',
    'timer|Require movement':'timer.require_movement','timer|Require fall':'timer.require_falling',
    'timer|Require damage':'timer.require_hurt','timer|Require lag':'timer.require_position_trail',
    'timer|Speed':'timer.factor','timer|Pulse ticks':'timer.interval_ticks',
    'fake-lag|Mode':'fake_lag.mode','fake-lag|Flush on hit':'fake_lag.cancel_on_recent_attack',
    'fake-lag|Flush on damage':'fake_lag.cancel_on_hurt','fake-lag|Weapons only':'fake_lag.require_weapon',
    'fake-lag|Legit mode':'fake_lag.alternate','fake-lag|Breadcrumbs':'fake_lag.show_trail',
    'fake-lag|Bidirectional':'fake_lag.bidirectional',
    'fake-lag|Limit':'fake_lag.event_limit','fake-lag|Static delay':'fake_lag.delay_millis',
    'anti-bot|Not in player list':'anti_bot.require_roster','chest-stealer|Check title':'chest_stealer.title_filter',
    'fast-place|Delay ticks':'fast_place.use_delay','block-in|Bed finder':'block_in.orient_to_bed',
    'block-in|Place delay':'block_in.post_use_delay','block-in|Switch delay':'block_in.aim_delay',
    'block-in|Lock input':'block_in.suppress_movement','block-in|Center crosshair':'block_in.restore_view',
    'auto-soup|Mode':'auto_soup.mode','auto-soup|Drop bowls':'auto_soup.drop_bowl',
    'macros|Pearl':'macros.pearl_key','macros|Golden head':'macros.head_key','macros|Golden apple':'macros.apple_key',
    'macros|Health potion':'macros.potion_key','macros|Rod':'macros.rod_key','macros|Projectile':'macros.throwable_key',
    'auto-item|Require sneak':'auto_item.require_sneak','auto-item|Auto tool':'auto_item.tool',
    'auto-item|Auto sword':'auto_item.weapon','auto-item|Auto axe':'auto_item.axe_switch',
    'auto-item|Auto lava':'auto_item.lava','auto-item|Auto water':'auto_item.water',
    'auto-item|Auto shield':'auto_item.axe_hold','auto-item|Shield duration':'auto_item.axe_hold_ms',
    'right-clicker|Blocks only':'right_clicker.blocks_only','right-clicker|Wool only':'right_clicker.wool_only',
    'right-clicker|Projectiles':'right_clicker.throwables_only','right-clicker|Inventory':'right_clicker.shift_inventory',
    'right-clicker|Ignore left click':'right_clicker.pause_while_left','right-clicker|CPS':'right_clicker.rate',
    'fast-break|Tools only':'fast_break.require_tool','fast-break|Instant':'fast_break.instant',
    'fast-break|Ignore beds':'fast_break.ignore_beds','fast-break|Multiplier':'fast_break.damage_multiplier',
    'fast-break|Delay':'fast_break.hit_delay','refill|Items':'refill.item_mode',
    'refill|Clear hotbar':'refill.merge_stacks','refill|Auto refill':'refill.automatic',
    'refill|Refill warning':'refill.warning',
    'auto-totem|Switch back':'auto_totem.restore_offhand','friends|Middle click friends':'friends.middle_button',
    'options|Fullbright':'options.brightness','options|No jump delay':'options.clear_jump_delay',
    'fake-lag|Lag key':'fake_lag.virtual_key',
    'right-clicker|Start delay':'right_clicker.startup_delay_ms',
    'auto-clicker|Butterfly':'auto_clicker.short_release','auto-clicker|Delay first hit':'auto_clicker.wait_for_fall',
    'auto-clicker|Block break':'auto_clicker.hold_to_mine',
    'auto-clicker|Inventory':'auto_clicker.shift_container_click',
    'auto-clicker|Easy refill':'auto_clicker.fast_container_click',
    'auto-clicker|Block hit mode':'auto_clicker.right_mode',
    'auto-clicker|Block require hold':'auto_clicker.require_right_down',
    'aim-assist|Vertical':'aim_assist.adjust_pitch',
    'velocity|First hit only':'velocity.check_target_hurt',
    'velocity|Delay ticks':'velocity.hurt_offset',
    'hud|Logo':'hud.show_badge',
    'hud|Watermark':'hud.show_title',
    'hud|Show module details':'hud.show_module_details',
    'hud|Scale':'hud.scale','hud|Module scale':'hud.module_scale',
    'name-tags|Range':'name_tags.range',
    'name-tags|Distance scaling':'name_tags.fixed_scale',
    'name-tags|Vanilla tags':'name_tags.legacy_host_text',
    'outlines|Thickness':'outlines.outline_width',
    'outlines|Glow size':'outlines.effect_strength',
    'block-esp|Thickness':'block_esp.outline_width',
    'block-esp|Beds':'block_esp.bed',
    'block-esp|Obsidian':'block_esp.obsidian',
    'block-esp|Ancient debris':'block_esp.ancient_debris',
    'block-esp|Emerald':'block_esp.emerald_ore',
    'block-esp|Diamond':'block_esp.diamond_ore',
    'block-esp|Gold':'block_esp.gold_ore',
    'block-esp|Iron':'block_esp.iron_ore',
    'block-esp|Redstone':'block_esp.redstone_ore',
    'block-esp|Lapis':'block_esp.lapis_ore',
    'block-esp|Quartz':'block_esp.quartz_ore',
    'block-esp|Spawners':'block_esp.spawner',
    'block-esp|Chests':'block_esp.chest',
    'block-esp|Ender chests':'block_esp.ender_chest',
    'radar|Distance':'radar.radius',
    'radar|Scale':'radar.scale',
    'freelook|Key':'freelook.virtual_key',
    'chat|Key':'chat.hotkey',
    'chat|Scale':'chat.panel_scale',
    'chat|Text size':'chat.text_scale',
    'block-in|Key':'block_in.virtual_key',
    'block-in|Speed':'block_in.speed',
    'auto-soup|Key':'auto_soup.virtual_key',
    'refill|Refill key':'refill.trigger_key',
    'timer|Freeze key':'timer.pause_key',
    'player-esp|Range':'player_esp.world_box_range',
    'player-esp|Box rounding':'player_esp.screen_rounding',
    'player-esp|Box thickness':'player_esp.world_box_width',
    'fireballs|Scale':'fireballs.scale_adjustment',
    'item-esp|Range':'item_esp.range','item-esp|Show stack size':'item_esp.show_count',
    'item-esp|Emeralds':'item_esp.emerald_enabled',
    'item-esp|Diamonds':'item_esp.diamond_enabled',
    'item-esp|Gold ingots':'item_esp.gold_enabled',
    'item-esp|Iron ingots':'item_esp.iron_enabled',
    'item-esp|Golden apples':'item_esp.golden_apple_enabled',
    'item-esp|Weapons':'item_esp.weapons_enabled',
    'item-esp|Miscellaneous items':'item_esp.other_enabled',
    'tracers|Off screen only':'tracers.hide_onscreen',
    'tracers|Range':'tracers.range',
    'tracers|Scale':'tracers.scale_adjustment',
    'anti-bot|Always invisible':'anti_bot.require_visible',
    'anti-bot|Always stationary':'anti_bot.require_movement',
    'anti-bot|Never on ground':'anti_bot.require_grounded',
    'chest-stealer|Real inputs':'chest_stealer.shift_click',
    'chest-stealer|Speed':'chest_stealer.speed',
    'chest-stealer|Max blocks':'chest_stealer.block_limit',
    'chest-stealer|Max projectiles':'chest_stealer.other_limit',
    'auto-soup|Min health':'auto_soup.health_threshold',
    'auto-soup|Auto soup delay':'auto_soup.delay_ticks',
    'macros|Min health':'macros.health_threshold',
    'macros|Rod duration':'macros.repeat_delay_ms',
    'auto-item|Delay':'auto_item.mining_ticks',
    'auto-item|Water speed':'auto_item.water_setting',
    'refill|Speed':'refill.speed',
    'refill|Real inputs':'refill.shift_click',
    'auto-totem|Delay':'auto_totem.delay_ms',
    'auto-totem|Health':'auto_totem.health_threshold',
    'friends|Ignore friends for visuals':'friends.hide_members',
    'teams|Ignore teams for visuals':'teams.hide_teammates',
    'options|No hit delay':'options.clear_miss_time',
    'options|No use delay':'options.resume_food_use',
    'options|Graphics':'block_esp.effect_mode',
    'options|Bloom':'block_esp.effect_strength',
  };
  const colorAliases = {
    'player-esp|Box color':['player_esp.world_box_red','player_esp.world_box_green','player_esp.world_box_blue'],
    'player-esp|Skeleton color':['player_esp.skeleton_red','player_esp.skeleton_green','player_esp.skeleton_blue'],
    'chams|Enemy color':['chams.visible_red','chams.visible_green','chams.visible_blue'],
    'outlines|Enemy color':['outlines.red','outlines.green','outlines.blue'],
    'tracers|Enemy color':['tracers.red','tracers.green','tracers.blue'],
    'radar|Enemy color':['radar.player_red','radar.player_green','radar.player_blue'],
    'radar|Fireballs':['radar.fireball_red','radar.fireball_green','radar.fireball_blue'],
    'friends|Friend color':['friends.red','friends.green','friends.blue'],
    'teams|Team color':['teams.red','teams.green','teams.blue'],
    'hud|Primary color':['hud.accent_red','hud.accent_green','hud.accent_blue'],
    'radar|Entity color':['radar.other_red','radar.other_green','radar.other_blue'],
    'chat|Color':['chat.accent_red','chat.accent_green','chat.accent_blue'],
    'chams|Hidden color':['chams.occluded_red','chams.occluded_green','chams.occluded_blue'],
    'trajectories|Close color':['trajectories.line_red','trajectories.line_green','trajectories.line_blue'],
    'trajectories|Far color':['trajectories.distant_red','trajectories.distant_green','trajectories.distant_blue'],
    'trajectories|Bow color':['trajectories.charging_red','trajectories.charging_green','trajectories.charging_blue'],
    'trajectories|Show entity hit':['trajectories.entity_red','trajectories.entity_green','trajectories.entity_blue'],
    'trajectories|Show block hit':['trajectories.marker_red','trajectories.marker_green','trajectories.marker_blue'],
    'trajectories|Show arrows':['trajectories.arrow_red','trajectories.arrow_green','trajectories.arrow_blue'],
    'trajectories|Show fireballs':['trajectories.fireball_red','trajectories.fireball_green','trajectories.fireball_blue'],
    'trajectories|Show others':['trajectories.throwable_red','trajectories.throwable_green','trajectories.throwable_blue'],
    'target-indicator|Color':['target_indicator.red','target_indicator.green','target_indicator.blue'],
    'fireballs|Color':['fireballs.red','fireballs.green','fireballs.blue'],
    'reach|Show backtrack':['reach.trail_red','reach.trail_green','reach.trail_blue'],
    'name-tags|Override name color':['name_tags.red','name_tags.green','name_tags.blue'],
    'block-esp|Beds':['block_esp.bed_red','block_esp.bed_green','block_esp.bed_blue'],
    'block-esp|Obsidian':['block_esp.obsidian_red','block_esp.obsidian_green','block_esp.obsidian_blue'],
    'block-esp|Ancient debris':['block_esp.ancient_debris_red','block_esp.ancient_debris_green','block_esp.ancient_debris_blue'],
    'block-esp|Emerald':['block_esp.emerald_ore_red','block_esp.emerald_ore_green','block_esp.emerald_ore_blue'],
    'block-esp|Diamond':['block_esp.diamond_ore_red','block_esp.diamond_ore_green','block_esp.diamond_ore_blue'],
    'block-esp|Gold':['block_esp.gold_ore_red','block_esp.gold_ore_green','block_esp.gold_ore_blue'],
    'block-esp|Iron':['block_esp.iron_ore_red','block_esp.iron_ore_green','block_esp.iron_ore_blue'],
    'block-esp|Redstone':['block_esp.redstone_ore_red','block_esp.redstone_ore_green','block_esp.redstone_ore_blue'],
    'block-esp|Lapis':['block_esp.lapis_ore_red','block_esp.lapis_ore_green','block_esp.lapis_ore_blue'],
    'block-esp|Quartz':['block_esp.quartz_ore_red','block_esp.quartz_ore_green','block_esp.quartz_ore_blue'],
    'block-esp|Spawners':['block_esp.spawner_red','block_esp.spawner_green','block_esp.spawner_blue'],
    'block-esp|Chests':['block_esp.chest_red','block_esp.chest_green','block_esp.chest_blue'],
    'block-esp|Ender chests':['block_esp.ender_chest_red','block_esp.ender_chest_green','block_esp.ender_chest_blue'],
    'item-esp|Emeralds':['item_esp.emerald_red','item_esp.emerald_green','item_esp.emerald_blue'],
    'item-esp|Diamonds':['item_esp.diamond_red','item_esp.diamond_green','item_esp.diamond_blue'],
    'item-esp|Gold ingots':['item_esp.gold_red','item_esp.gold_green','item_esp.gold_blue'],
    'item-esp|Iron ingots':['item_esp.iron_red','item_esp.iron_green','item_esp.iron_blue'],
    'item-esp|Golden apples':['item_esp.golden_apple_red','item_esp.golden_apple_green','item_esp.golden_apple_blue'],
    'item-esp|Weapons':['item_esp.weapons_red','item_esp.weapons_green','item_esp.weapons_blue'],
    'item-esp|Miscellaneous items':['item_esp.other_red','item_esp.other_green','item_esp.other_blue'],
    'fake-lag|Breadcrumbs':['fake_lag.red','fake_lag.green','fake_lag.blue'],
  };
  const invertedAliases = { 'name-tags|Distance scaling': true };
  const multiSelect = {
    'teams|Team mode': {
      ids: ['teams.match_object', 'teams.match_prefix'],
      read: ([object, prefix]) => object ? 2 : prefix ? 1 : 0,
      write: value => value === 2 ? [1, 0] : value === 1 ? [0, 1] : [0, 0]
    }
  };
  const multiToggle = {
    'player-esp|Invisibles': [
      'player_esp.world_box_invisible', 'player_esp.skeleton_invisible', 'player_esp.screen_invisible',
      'outlines.show_invisible'
    ],
    'anti-bot|Ignore for visuals': [
      'anti_bot.apply_to_radar', 'player_esp.world_box_excluded', 'player_esp.skeleton_excluded',
      'player_esp.screen_excluded', 'outlines.hide_excluded', 'tracers.hide_excluded',
      'name_tags.hide_excluded', 'chams.hide_excluded'
    ],
    'hud|Lower case':['hud.lowercase_title','hud.lowercase_modules','hud.lowercase_notices'],
    'friends|Ignore friends for combat': [
      'aim_assist.exclude_listed', 'triggerbot.exclude_listed', 'backtrack.exclude_listed',
      'lag_range.exclude_listed', 'strafe.exclude_listed', 'auto_item.exclude_listed',
      'fake_lag.exclude_listed'
    ],
    'teams|Ignore teams for combat': [
      'aim_assist.exclude_teammates', 'triggerbot.exclude_teammates', 'backtrack.exclude_teammates',
      'lag_range.exclude_teammates', 'strafe.exclude_teammates', 'auto_item.exclude_teammates'
    ],
    'anti-bot|Ignore for combat': [
      'aim_assist.exclude_classified_players', 'triggerbot.exclude_classified_players',
      'backtrack.exclude_classified_players', 'lag_range.exclude_classified_players',
      'strafe.exclude_classified_players', 'auto_item.exclude_classified_players',
      'fake_lag.exclude_classified_players'
    ],
    'options|Axes are weapons': [
      'auto_clicker.allow_axe', 'triggerbot.allow_axe', 'aim_assist.allow_axe',
      'backtrack.allow_axe', 'lag_range.allow_axe', 'fake_lag.allow_axe',
      'chest_stealer.allow_axe', 'refill.allow_axe', 'item_esp.allow_axe'
    ]
  };
  const espRanges = ['player_esp.world_box_range', 'player_esp.skeleton_range', 'player_esp.screen_range', 'outlines.range'];
  // The original has one graphics selector (+0x6c4) and a single weight
  // (+0x6c8) for the combined world pass. The host API keeps per-layer fields.
  const graphicsModes = ['block_esp.effect_mode', 'item_esp.effect_mode', 'player_esp.world_box_effect',
    'player_esp.skeleton_effect', 'hud.mode'];
  const bloomStrengths = ['block_esp.effect_strength', 'item_esp.effect_strength', 'player_esp.world_box_strength'];
  const sharedEdits = new Map([espRanges, graphicsModes, bloomStrengths].map(ids => [ids[0], ids]));
  const sharedHints = new Map([
    [espRanges, '各叠层距离不同。滑块显示方框距离，调整时同步方框、骨架、屏幕叠层和轮廓。'],
    [graphicsModes, '各模块画质不同。这里显示 Block ESP 的画质，重新选择时同步各模块。'],
    [bloomStrengths, '各模块发光强度不同。这里显示 Block ESP 的强度，调整时同步方块、物品和玩家方框。'],
  ]);
  const colorEnable = {
    'teams|Team color':'teams.tint_teammates',
    'friends|Friend color':'friends.tint_members',
    'player-esp|Box color':'player_esp.world_box_fixed_rgb',
    'player-esp|Skeleton color':'player_esp.skeleton_gpu_color',
    'outlines|Enemy color':'outlines.fixed_rgb',
    'radar|Enemy color':'radar.fixed_player_color',
    'tracers|Enemy color':'tracers.fixed_rgb'
  };
  let state = null, pendingKey = null;
  let activeSelect = null, activeColorDrag = null;
  let tooltipSeq = 0;
  const tooltipEntries = new WeakMap();
  let saves = Promise.resolve(), queued = 0, stateTicket = 0;
  let displayedChatSession = null, chatReading = false, chatSending = false;
  const pendingSettings = new Map();
  const $ = id => document.getElementById(id);
  const cards = [...document.querySelectorAll('.module-card')];
  const byId = id => state && Array.isArray(state.fields) ? state.fields.find(f => f.id === id) : null;
  const supported = f => !!f && f.supported !== false;
  const settingKey = (version, id) => version + ' ' + id;
  const value = f => {
    if (!f) return null;
    const pending = pendingSettings.get(settingKey(state.version, f.id));
    return pending?.value ?? (state.connected ? f.value : f.saved ? f.desired : null);
  };
  const accepts = (field, number) => supported(field) && Number.isFinite(number) &&
    (!field.positive || number > 0) &&
    (field.type !== 'integer' || Number.isInteger(number)) &&
    (field.type !== 'boolean' || number === 0 || number === 1) &&
    (field.minimum === undefined || number >= field.minimum) &&
    (field.maximum === undefined || number <= field.maximum);
  const enabledField = mod => {
    const ordinal = moduleOrdinal[mod];
    if (ordinal === undefined) return null;
    if (mod === 'options') return byId('options.inputs_enabled');
    return state && state.fields.find(f => f.ordinal === ordinal && f.id.endsWith('.enabled')) || null;
  };
  const keyField = mod => {
    const display = byId(mod.replaceAll('-', '_') + '.hud_key');
    return supported(display) ? display : byId(keyFields[mod]);
  };
  const fieldFor = (mod, label) => { const id = aliases[mod + '|' + label]; return id ? byId(id) : null; };
  const colorFieldsFor = (mod, label) => { const ids = colorAliases[mod + '|' + label]; if (!ids) return null; const fs = ids.map(byId); return fs.every(Boolean) ? fs : null; };

  // Native module 31 stores one box switch, one 0..3 mode and one colour/width
  // set. The backend splits 2D (0/1) and 3D (2/3) into two field families.
  const playerBox = {
    enabled: 'player_esp.enabled',
    worldEnabled: 'player_esp.world_boxes', worldMode: 'player_esp.world_box_mode',
    worldFixed: 'player_esp.world_box_fixed_rgb', worldWidth: 'player_esp.world_box_width',
    worldRgb: ['player_esp.world_box_red', 'player_esp.world_box_green', 'player_esp.world_box_blue'],
    screenEnabled: 'player_esp.screen_box', screenMode: 'player_esp.screen_box_mode',
    screenFixed: 'player_esp.screen_box_fixed_rgb', screenWidth: 'player_esp.screen_box_width',
    screenRgb: ['player_esp.screen_box_red', 'player_esp.screen_box_green', 'player_esp.screen_box_blue'],
    cpuSkeletonRgb: ['player_esp.skeleton_cpu_red', 'player_esp.skeleton_cpu_green', 'player_esp.skeleton_cpu_blue'],
  };
  const playerBoxFieldOrder = new Map([
    playerBox.enabled, playerBox.worldEnabled, playerBox.worldMode, playerBox.worldFixed,
    playerBox.worldRgb[0], playerBox.worldRgb[1], playerBox.worldRgb[2], playerBox.worldWidth,
    playerBox.screenEnabled, playerBox.screenMode, playerBox.screenWidth, playerBox.screenFixed,
    playerBox.screenRgb[0], playerBox.screenRgb[1], playerBox.screenRgb[2],
  ].map((id, index) => [id, index]));
  const boxModeChoices = new Map();
  const boxModeStorageKey = version => 'opendrip.playerBoxMode.' + version;
  const pendingFor = id => !!(state && pendingSettings.has(settingKey(state.version, id)));
  const fieldSaved = field => !!(field && (field.saved || pendingFor(field.id)));
  const numericValue = (id, fallback) => {
    const current = value(byId(id));
    if (current == null) return fallback;
    const n = Number(current);
    return Number.isFinite(n) ? n : fallback;
  };
  function rememberedBoxMode(version) {
    if (boxModeChoices.has(version)) return boxModeChoices.get(version);
    try {
      if (typeof localStorage !== 'undefined') {
        const stored = localStorage.getItem(boxModeStorageKey(version));
        if (stored !== null && /^[0-3]$/.test(stored)) {
          const n = Number(stored);
          boxModeChoices.set(version, n);
          return n;
        }
      }
    } catch (_) {}
    return null;
  }
  function rememberBoxMode(version, mode) {
    const n = Number(mode);
    if (!Number.isInteger(n) || n < 0 || n > 3) return;
    boxModeChoices.set(version, n);
    try {
      if (typeof localStorage !== 'undefined') localStorage.setItem(boxModeStorageKey(version), String(n));
    } catch (_) {}
  }
  function playerBoxFamily() {
    if (!state) return 'world';
    if (numericValue(playerBox.worldEnabled, 0) !== 0) return 'world';
    if (numericValue(playerBox.screenEnabled, 0) !== 0) return 'screen';
    const remembered = rememberedBoxMode(state.version);
    if (remembered !== null) return remembered < 2 ? 'screen' : 'world';
    const worldSaved = fieldSaved(byId(playerBox.worldMode));
    const screenSaved = fieldSaved(byId(playerBox.screenMode));
    if (screenSaved && !worldSaved) return 'screen';
    if (worldSaved && !screenSaved) return 'world';
    return 'world';
  }
  function boxModeChoiceAccepted(choice) {
    const pairs = playerBoxModePairs(choice);
    return !!pairs && pairs.every(([id, value]) => accepts(byId(id), Number(value)));
  }
  function playerBoxModeValue() {
    if (playerBoxFamily() === 'screen') {
      const screen = numericValue(playerBox.screenMode, 0);
      if (screen === 0 || screen === 1) return screen;
    }
    const world = numericValue(playerBox.worldMode, 3);
    if (world === 2 || world === 3) return world;
    const screen = numericValue(playerBox.screenMode, 0);
    return screen === 0 || screen === 1 ? screen : 3;
  }
  function playerBoxEnabled() {
    return (playerBoxFamily() === 'screen'
      ? numericValue(playerBox.screenEnabled, 0)
      : numericValue(playerBox.worldEnabled, 0)) !== 0;
  }
  function playerBoxWidthField() {
    return playerBoxFamily() === 'screen' ? playerBox.screenWidth : playerBox.worldWidth;
  }
  function playerBoxColorFields() {
    return playerBoxFamily() === 'screen' ? playerBox.screenRgb : playerBox.worldRgb;
  }
  function playerBoxColorEnableField() {
    return playerBoxFamily() === 'screen' ? playerBox.screenFixed : playerBox.worldFixed;
  }
  function copyBoxFamilyPairs(from, to, pairs) {
    if (from === to) return;
    const fixedFrom = from === 'screen' ? playerBox.screenFixed : playerBox.worldFixed;
    const fixedTo = to === 'screen' ? playerBox.screenFixed : playerBox.worldFixed;
    const rgbFrom = from === 'screen' ? playerBox.screenRgb : playerBox.worldRgb;
    const rgbTo = to === 'screen' ? playerBox.screenRgb : playerBox.worldRgb;
    const widthFrom = from === 'screen' ? playerBox.screenWidth : playerBox.worldWidth;
    const widthTo = to === 'screen' ? playerBox.screenWidth : playerBox.worldWidth;
    const fixed = numericValue(fixedFrom, 0);
    if (accepts(byId(fixedTo), fixed)) pairs.push([fixedTo, fixed]);
    for (let index = 0; index < rgbTo.length; ++index) {
      const channel = numericValue(rgbFrom[index], 1);
      if (accepts(byId(rgbTo[index]), channel)) pairs.push([rgbTo[index], channel]);
    }
    const width = numericValue(widthFrom, 1);
    if (accepts(byId(widthTo), width)) pairs.push([widthTo, width]);
  }
  function sortedBoxPairs(pairs) {
    return pairs.sort((a, b) => (playerBoxFieldOrder.get(a[0]) ?? 1e6) - (playerBoxFieldOrder.get(b[0]) ?? 1e6));
  }
  function playerBoxEnablePairs(on) {
    const mode = playerBoxModeValue();
    const pairs = mode <= 1
      ? [[playerBox.worldEnabled, 0], [playerBox.screenEnabled, on ? 1 : 0], [playerBox.screenMode, mode]]
      : [[playerBox.worldEnabled, on ? 1 : 0], [playerBox.worldMode, mode], [playerBox.screenEnabled, 0]];
    if (on && numericValue(playerBox.enabled, 0) !== 0) pairs.push([playerBox.enabled, 1]);
    return sortedBoxPairs(pairs);
  }
  function playerBoxModePairs(choice) {
    const mode = Number(choice);
    if (!Number.isInteger(mode) || mode < 0 || mode > 3) return null;
    const on = playerBoxEnabled();
    const oldFamily = playerBoxFamily();
    const newFamily = mode <= 1 ? 'screen' : 'world';
    const pairs = [];
    if (newFamily === 'screen') {
      pairs.push([playerBox.worldEnabled, 0]);
      copyBoxFamilyPairs(oldFamily, newFamily, pairs);
      pairs.push([playerBox.screenEnabled, on ? 1 : 0], [playerBox.screenMode, mode]);
    } else {
      pairs.push([playerBox.worldEnabled, on ? 1 : 0], [playerBox.worldMode, mode]);
      copyBoxFamilyPairs(oldFamily, newFamily, pairs);
      pairs.push([playerBox.screenEnabled, 0]);
    }
    if (on && numericValue(playerBox.enabled, 0) !== 0) pairs.push([playerBox.enabled, 1]);
    return sortedBoxPairs(pairs);
  }

  // Official lite key tables (js/modules/keybinds.js).
  const VIRTUAL_KEY_TO_NAME = {
    0:'None',4:'Mouse 3',6:'Mouse 4',5:'Mouse 5',49:'1',50:'2',51:'3',52:'4',53:'5',54:'6',55:'7',56:'8',57:'9',48:'0',
    189:'Minus',187:'Equals',8:'Backspace',9:'Tab',81:'Q',87:'W',69:'E',82:'R',84:'T',89:'Y',85:'U',73:'I',79:'O',80:'P',
    219:'L Bracket',221:'R Bracket',13:'Enter',162:'L Control',163:'R Control',65:'A',83:'S',68:'D',70:'F',71:'G',72:'H',
    74:'J',75:'K',76:'L',186:'Semicolon',222:'Apostrophe',192:'Grave',160:'L Shift',191:'Slash',90:'Z',88:'X',67:'C',86:'V',
    66:'B',78:'N',77:'M',188:'Comma',190:'Period',220:'Backslash',161:'R Shift',106:'Numpad Times',164:'L Alt',32:'Spacebar',
    20:'Caps Lock',112:'F1',113:'F2',114:'F3',115:'F4',116:'F5',117:'F6',118:'F7',119:'F8',120:'F9',121:'F10',19:'Pause',
    145:'Scroll Lock',103:'Numpad 7',104:'Numpad 8',105:'Numpad 9',109:'Numpad Minus',100:'Numpad 4',101:'Numpad 5',
    102:'Numpad 6',107:'Numpad +',97:'Numpad 1',98:'Numpad 2',99:'Numpad 3',96:'Numpad 0',110:'Numpad Period',44:'Prt Scn',
    122:'F11',123:'F12',124:'F13',125:'F14',126:'F15',127:'F16',128:'F17',129:'F18',130:'F19',131:'F20',132:'F21',
    133:'F22',134:'F23',135:'F24',165:'R Alt',144:'Num Lock',36:'Home',38:'Up',33:'Page Up',34:'Page Down',37:'Left',
    39:'Right',35:'End',40:'Down',45:'Insert',46:'Delete',91:'OS Left',92:'OS Right'
  };
  const KEY_TO_VIRTUAL_KEY = {
    Mouse3:4,Mouse4:6,Mouse5:5,Escape:0,Digit1:49,Digit2:50,Digit3:51,Digit4:52,Digit5:53,Digit6:54,Digit7:55,Digit8:56,
    Digit9:57,Digit0:48,Minus:189,Equal:187,Backspace:8,Tab:9,KeyQ:81,KeyW:87,KeyE:69,KeyR:82,KeyT:84,KeyY:89,KeyU:85,
    KeyI:73,KeyO:79,KeyP:80,BracketLeft:219,BracketRight:221,Enter:13,ControlLeft:162,ControlRight:163,KeyA:65,KeyS:83,
    KeyD:68,KeyF:70,KeyG:71,KeyH:72,KeyJ:74,KeyK:75,KeyL:76,Semicolon:186,Quote:222,Backquote:192,ShiftLeft:160,
    Backslash:191,KeyZ:90,KeyX:88,KeyC:67,KeyV:86,KeyB:66,KeyN:78,KeyM:77,Comma:188,Period:190,Slash:220,ShiftRight:161,
    NumpadMultiply:106,AltLeft:164,Space:32,CapsLock:20,F1:112,F2:113,F3:114,F4:115,F5:116,F6:117,F7:118,F8:119,F9:120,
    F10:121,Pause:19,ScrollLock:145,Numpad7:103,Numpad8:104,Numpad9:105,NumpadSubtract:109,Numpad4:100,Numpad5:101,
    Numpad6:102,NumpadAdd:107,Numpad1:97,Numpad2:98,Numpad3:99,Numpad0:96,NumpadDecimal:110,PrintScreen:44,F11:122,
    F12:123,F13:124,F14:125,F15:126,F16:127,F17:128,F18:129,F19:130,F20:131,F21:132,F22:133,F23:134,F24:135,
    AltRight:165,NumLock:144,Home:36,ArrowUp:38,PageUp:33,PageDown:34,ArrowLeft:37,ArrowRight:39,End:35,ArrowDown:40,
    Insert:45,Delete:46,OSLeft:91,MetaLeft:91,OSRight:92,MetaRight:92
  };
  const keyName = v => {
    const n = Number(v || 0);
    return VIRTUAL_KEY_TO_NAME[n] ?? ('VK ' + n);
  };

  // Official colour conversions (js/modules/color_picker.js), scaled to 0..255 internally.
  // The site's picker attributes call these hue/saturation/lightness, but the values are HSV:
  // saturation = chroma / max, lightness = max. hsl_to_rgb in color_picker.js implements that mapping.
  function rgbToHsv(r, g, b) {
    r /= 255; g /= 255; b /= 255;
    const max = Math.max(r, g, b), min = Math.min(r, g, b), d = max - min;
    let h = 0;
    if (d) {
      if (max === r) h = (g - b) / d + (g < b ? 6 : 0);
      else if (max === g) h = (b - r) / d + 2;
      else h = (r - g) / d + 4;
      h /= 6;
    }
    return [h, max === 0 ? 0 : d / max, max];
  }
  function hslToRgb(h, s, l) {
    let r, g, b;
    if (s === 0) r = g = b = Math.floor(255 * l + 0.5);
    else {
      const q = 6 * (h - Math.floor(h));
      const p = q - Math.floor(q);
      const v = l * (1 - s);
      const m = l * (1 - s * p);
      const n = l * (1 - s * (1 - p));
      switch (Math.floor(q)) {
        case 0: r = Math.floor(255 * l + 0.5); g = Math.floor(255 * n + 0.5); b = Math.floor(255 * v + 0.5); break;
        case 1: r = Math.floor(255 * m + 0.5); g = Math.floor(255 * l + 0.5); b = Math.floor(255 * v + 0.5); break;
        case 2: r = Math.floor(255 * v + 0.5); g = Math.floor(255 * l + 0.5); b = Math.floor(255 * n + 0.5); break;
        case 3: r = Math.floor(255 * v + 0.5); g = Math.floor(255 * m + 0.5); b = Math.floor(255 * l + 0.5); break;
        case 4: r = Math.floor(255 * n + 0.5); g = Math.floor(255 * v + 0.5); b = Math.floor(255 * l + 0.5); break;
        default: r = Math.floor(255 * l + 0.5); g = Math.floor(255 * v + 0.5); b = Math.floor(255 * m + 0.5); break;
      }
    }
    return [r, g, b];
  }
  const clamp = (n, lo, hi) => Math.min(hi, Math.max(lo, n));
  const rgbText = ints => `rgb(${Math.round(ints[0])}, ${Math.round(ints[1])}, ${Math.round(ints[2])})`;

  const classAdd = (el, name) => { if (el && el.classList && typeof el.classList.add === 'function') el.classList.add(name); };
  const classRemove = (el, name) => { if (el && el.classList && typeof el.classList.remove === 'function') el.classList.remove(name); };
  const classToggle = (el, name, on) => { if (el && el.classList && typeof el.classList.toggle === 'function') el.classList.toggle(name, on); };
  const qs = (root, sel) => root && typeof root.querySelector === 'function' ? root.querySelector(sel) : null;
  const qsa = (root, sel) => root && typeof root.querySelectorAll === 'function' ? [...root.querySelectorAll(sel)] : [];
  const docAll = sel => typeof document.querySelectorAll === 'function' ? [...document.querySelectorAll(sel)] : [];
  const later = (fn, ms) => {
    if (typeof setTimeout !== 'function') { fn(); return null; }
    return setTimeout(fn, ms);
  };
  const nowMs = () => (typeof performance !== 'undefined' && performance.now ? performance.now() : Date.now());
  const swing = t => 0.5 - Math.cos(t * Math.PI) / 2;
  function animateFrames(duration, easing, step, done) {
    if (typeof requestAnimationFrame !== 'function' || !(duration > 0)) {
      step(1);
      if (done) done();
      return;
    }
    const start = nowMs();
    const tick = () => {
      const t = Math.min(1, (nowMs() - start) / duration);
      step(easing(t));
      if (t < 1) requestAnimationFrame(tick);
      else if (done) done();
    };
    requestAnimationFrame(tick);
  }
  const isVisible = el => {
    if (!el) return false;
    if (typeof getComputedStyle === 'function') return getComputedStyle(el).display !== 'none' && el.getClientRects().length > 0;
    return el.style ? el.style.display !== 'none' : true;
  };
  const jqWidth = el => {
    if (!el || typeof el.getBoundingClientRect !== 'function') return 0;
    const r = el.getBoundingClientRect();
    if (!r || typeof getComputedStyle !== 'function') return r?.width || 0;
    const c = getComputedStyle(el);
    return r.width - (parseFloat(c.paddingLeft) || 0) - (parseFloat(c.paddingRight) || 0) -
      (parseFloat(c.borderLeftWidth) || 0) - (parseFloat(c.borderRightWidth) || 0);
  };
  const jqHeight = el => {
    if (!el || typeof el.getBoundingClientRect !== 'function') return 0;
    const r = el.getBoundingClientRect();
    if (!r || typeof getComputedStyle !== 'function') return r?.height || 0;
    const c = getComputedStyle(el);
    return r.height - (parseFloat(c.paddingTop) || 0) - (parseFloat(c.paddingBottom) || 0) -
      (parseFloat(c.borderTopWidth) || 0) - (parseFloat(c.borderBottomWidth) || 0);
  };

  function setClass(label, on) {
    if (!label || !label.classList) return;
    label.classList.toggle('is-checked', !!on);
    label.classList.toggle('is-indeterminate', !!label.querySelector && !!label.querySelector('input')?.indeterminate);
  }
  function setCheck(input, on) {
    if (!input) return;
    input.checked = !!on;
    const label = input.closest ? input.closest('label') : null;
    if (label && label.classList) {
      label.classList.toggle('is-checked', !!on);
      label.classList.toggle('is-disabled', !!input.disabled);
      label.classList.toggle('is-indeterminate', !!input.indeterminate);
    }
  }

  // Slider geometry mirrors lite.js: g() for the clamped hover/current marker and b() for the always-visible marker.
  function sliderRange(slider, field) {
    if (!supported(field)) return null;
    const origin = Number(slider.getAttribute('min'));
    const originalMax = Number(slider.getAttribute('max'));
    const originalStep = Number(slider.getAttribute('step') || 1);
    const step = field.type === 'integer' ? Math.max(1, Math.ceil(originalStep)) : originalStep;
    const minimum = Math.max(origin, field.minimum ?? origin);
    const maximum = Math.min(originalMax, field.maximum ?? originalMax);
    let first = Math.ceil((minimum - origin) / step - 1e-8);
    const last = Math.floor((maximum - origin) / step + 1e-8);
    const at = tick => Number((origin + tick * step).toFixed(9));
    if (field.positive && at(first) <= 0) first = Math.floor(-origin / step + 1e-8) + 1;
    if (first > last || !accepts(field, at(first)) || !accepts(field, at(last))) return null;
    return { min: at(first), max: at(last), step, atFraction: fraction => at(first + Math.round(fraction * (last - first))) };
  }
  function sliderFraction(slider) {
    const min = parseFloat(slider.getAttribute('min'));
    const max = parseFloat(slider.getAttribute('max'));
    const v = parseFloat(slider.getAttribute('data-val'));
    if (!Number.isFinite(min) || !Number.isFinite(max) || !Number.isFinite(v) || max === min) return 0;
    return clamp((v - min) / (max - min), 0, 1);
  }
  function sliderGeometry(slider, fraction) {
    const bg = qs(slider, '.setting-slider-bg');
    const curA = qs(slider, '.setting-slider-current-a');
    const curB = qs(slider, '.setting-slider-current-b');
    if (!bg || !curA || !curB) return;
    const bgW = jqWidth(bg);
    const minW = jqWidth(qs(slider, '.setting-slider-min'));
    const maxW = jqWidth(qs(slider, '.setting-slider-max'));
    let a = (bgW - 15) * fraction;
    if (a < minW + 3) a = minW + 3;
    else if (a > bgW - maxW - 15) a = bgW - maxW - 15;
    if (curA.style) curA.style.left = a + 'px';
    if (curB.style) curB.style.left = (bgW - 15) * fraction + 'px';
  }
  function sliderGeometryAll() {
    for (const slider of docAll('.setting-slider')) {
      if (!isVisible(slider)) continue;
      sliderGeometry(slider, sliderFraction(slider));
    }
  }
  const setSlider = (el, val) => {
    if (!el) return;
    const range = sliderRange(el, byId(el.dataset.field));
    if (!range) return;
    const {min, max} = range;
    const format = number => Number(number).toFixed(Number(el.getAttribute('decimals') || 0));
    const fraction = val == null ? 0 : clamp((Number(val) - min) / ((max - min) || 1), 0, 1);
    const text = val == null ? '—' : format(val);
    el.setAttribute('data-val', val == null ? '' : text);
    el.setAttribute('aria-valuemin', min);
    el.setAttribute('aria-valuemax', max);
    el.setAttribute('aria-valuenow', val == null ? min : Number(val));
    el.setAttribute('aria-valuetext', val == null ? 'Unset' : text);
    const fg = qs(el, '.setting-slider-fg');
    if (fg) fg.style.width = (fraction * 100 < 4 ? 4 : fraction * 100) + '%';
    qsa(el, '.setting-slider-min-value').forEach(x => { x.textContent = format(min); });
    qsa(el, '.setting-slider-max-value').forEach(x => { x.textContent = format(max); });
    qsa(el, '.setting-slider-current-value').forEach(x => { x.textContent = text; });
    sliderGeometry(el, fraction);
  };
  const setSelect = (input, val) => {
    if (!input) return;
    const label = document.querySelector('label[for="' + input.id + '"]');
    const hidden = document.querySelector('input[type=hidden][name="' + input.id + '"]');
    const item = val == null ? null : [...document.querySelectorAll('.mdl-menu__item[for="' + input.id + '"]')]
      .find(x => Number(x.getAttribute('data-val')) === Number(val));
    if (label) {
      label.setAttribute('data-val', val ?? '');
      label.textContent = item ? item.textContent.trim() : (val ?? '—');
    }
    if (hidden) hidden.value = val ?? '';
  };
  const setKey = (el, val) => { if (!el) return; el.setAttribute('data-val', String(val || 0)); el.textContent = keyName(val); };

  function readHsl(row) {
    const holder = qs(row, '.color-picker-holder');
    return [
      Number(holder?.getAttribute('hue') || 0),
      Number(holder?.getAttribute('saturation') || 0),
      Number(holder?.getAttribute('lightness') || 1)
    ];
  }
  function applyHsl(row, [h, s, l]) {
    h = ((h % 1) + 1) % 1;
    s = clamp(s, 0, 1);
    l = clamp(l, 0, 1);
    const holder = qs(row, '.color-picker-holder');
    const picker = qs(row, '.color-picker');
    const button = qs(row, '.color-picker-button');
    if (holder) {
      holder.setAttribute('hue', String(h));
      holder.setAttribute('saturation', String(s));
      holder.setAttribute('lightness', String(l));
    }
    const actual = hslToRgb(h, s, l);
    if (button && button.style) button.style.backgroundColor = rgbText(actual);
    if (picker) {
      const inner = qs(picker, '.color-picker-inner');
      if (inner && inner.style) inner.style.backgroundColor = rgbText(hslToRgb(h, 1, 1));
      const selector = qs(picker, '.color-picker-selector');
      if (selector && selector.style) {
        selector.style.left = 100 * s + '%';
        selector.style.top = 100 * (1 - l) + '%';
      }
      const hueSelector = qs(picker, '.hue-slider-selector');
      if (hueSelector && hueSelector.style) hueSelector.style.top = 100 * h + '%';
    }
    return actual.map(channel => channel / 255);
  }
  const setColor = (row, rgb) => {
    const scaled = rgb.map(v => clamp(Number(v) || 0, 0, 1) * 255);
    return applyHsl(row, rgbToHsv(scaled[0], scaled[1], scaled[2]));
  };
  const markUnwired = (row, on) => { row.classList.toggle('unwired', !!on); row.style.opacity = on ? '.45' : ''; row.title = on ? 'OpenDrip 后端尚未接入此设置' : ''; };

  function syncColorToggle(row, input, usableColor, enableField) {
    const swatch = qs(row, '.color-picker-button');
    if (!swatch) return;
    const trigger = swatch.closest ? swatch.closest('.picker-button') : row.querySelector('.picker-button');
    const picker = qs(row, '.color-picker');
    const showTrigger = usableColor && (!input || input.checked) && (!enableField || supported(enableField));
    swatch.tabIndex = showTrigger ? 0 : -1;
    swatch.setAttribute('aria-disabled', String(!showTrigger));
    if (trigger) trigger.style.display = showTrigger ? 'block' : 'none';
    if (!showTrigger) {
      if (picker) picker.style.display = 'none';
      classAdd(row, 'module-setting');
      swatch.setAttribute('aria-expanded', 'false');
    }
  }

  function setModule(mod) {
    const card = cards.find(c => c.getAttribute('module') === mod);
    if (!card || !state) return;
    const network = card.querySelector('.opendrip-network-delay');
    if (network) { network.hidden = true; network.textContent = ''; }
    const toggle = card.querySelector('#' + mod + '__enabled');
    const ef = enabledField(mod);
    if (toggle) {
      toggle.disabled = !supported(ef);
      setCheck(toggle, !!value(ef));
      const label = toggle.closest('label');
      if (label && label.classList) label.classList.toggle('is-disabled', !!toggle.disabled);
    }
    const kf = keyField(mod);
    const headerKey = card.querySelector('#' + mod + '__keybind');
    if (headerKey) {
      const displayKey = kf?.id.endsWith('.hud_key');
      if (pendingKey?.control !== headerKey) setKey(headerKey, value(kf));
      headerKey.tabIndex = supported(kf) ? 0 : -1;
      headerKey.setAttribute('aria-disabled', String(!supported(kf)));
      headerKey.style.opacity = supported(kf) ? '' : '.45';
      if (headerKey.hasAttribute && headerKey.hasAttribute('title') && typeof headerKey.removeAttribute === 'function') headerKey.removeAttribute('title');
      if (supported(kf)) headerKey.setAttribute('aria-label', (displayKey ? 'HUD list key' : 'Module key') + ' · ' + kf.module);
    }
    for (const row of card.querySelectorAll('.module-setting')) {
      const labelEl = row.querySelector('span[module]');
      const label = labelEl?.dataset.officialLabel ?? labelEl?.textContent.trim() ?? '';
      const isBoxToggle = mod === 'player-esp' && label === 'Box';
      const isBoxMode = mod === 'player-esp' && label === 'Box mode';
      const isBoxColor = mod === 'player-esp' && label === 'Box color';
      const isBoxThickness = mod === 'player-esp' && label === 'Box thickness';
      const f = isBoxThickness ? byId(playerBoxWidthField()) || fieldFor(mod, label) : fieldFor(mod, label);
      const cf = isBoxColor ? playerBoxColorFields().map(byId) : colorFieldsFor(mod, label);
      const hideBits = {'Hide combat':1,'Hide visuals':2,'Hide movement':4,'Hide utility':8};
      const hideBit = hideBits[label];
      const boxToggleUsable = [playerBox.worldEnabled, playerBox.screenEnabled].every(id => supported(byId(id)));
      const boxModeUsable = [playerBox.worldMode, playerBox.screenMode].every(id => supported(byId(id)));
      const usable = isBoxToggle ? boxToggleUsable : isBoxMode ? boxModeUsable : !!f && f.supported !== false;
      const usableColor = !!cf && cf.every(x => x && x.supported !== false);
      const ms = multiSelect[mod + '|' + label];
      const usableMulti = !!ms && ms.ids.every(id => { const x = byId(id); return x && x.supported !== false; });
      const toggleIds = multiToggle[mod + '|' + label];
      // Only include fields exposed by this client (e.g. Chams is legacy only).
      const mtIds = toggleIds?.filter(id => supported(byId(id)));
      const usableToggle = !!mtIds?.length;
      if (hideBit) {
        const hidden = byId('hud.hidden_module_categories');
        const enabled = !!(hidden && (Number(value(hidden)) & hideBit));
        const input = row.querySelector('input[type=checkbox].setting-checkbox');
        if (input) { input.disabled = !hidden; input.checked = enabled; setClass(input.closest('label'), enabled); }
        row.dataset.hideBit = String(hideBit);
        row.dataset.field = hidden ? hidden.id : '';
        markUnwired(row, !hidden);
        continue;
      }
      markUnwired(row, !usable && !usableColor && !usableMulti && !usableToggle);
      if (usable && labelEl?.dataset.officialLabel) row.title = labelEl.title;
      if ((isBoxToggle || isBoxMode)) delete row.dataset.field;
      else if (usable) row.dataset.field = f.id;
      else delete row.dataset.field;
      if (isBoxToggle) row.dataset.boxToggle = usable ? '1' : '';
      else delete row.dataset.boxToggle;
      if (isBoxMode) row.dataset.compositeSelect = usable ? 'player-esp|Box mode' : '';
      else delete row.dataset.compositeSelect;
      const input = row.querySelector('input[type=checkbox].setting-checkbox');
      const slider = row.querySelector('.setting-slider');
      const select = row.querySelector('input.mdl-textfield__input[readonly]');
      const color = row.querySelector('.color-picker-holder');
      const bind = row.querySelector('.bind-button');
      if (color) {
        // The small checkbox next to a colour picker is the feature toggle
        // (for example "use team colour"); it is saved through a boolean
        // field when the backend has one, otherwise it only reveals the picker.
        // Composite rows also expose the toggle as their regular boolean alias.
        const enableId = isBoxColor ? playerBoxColorEnableField() : colorEnable[mod + '|' + label];
        const aliasToggle = !enableId && f?.type === 'boolean' ? f : null;
        const enableField = enableId ? byId(enableId) : aliasToggle;
        const requiresEnable = !!enableId || !!aliasToggle;
        row.dataset.colorIds = usableColor ? cf.map(x => x.id).join(' ') : '';
        row.dataset.colorEnable = enableField ? enableField.id : '';
        if (input) {
          input.disabled = !usableColor || (requiresEnable && !supported(enableField));
          input.checked = enableField ? !!value(enableField) : true;
          setClass(input.closest('label'), input.checked);
          const labelNode = input.closest('label');
          if (labelNode && labelNode.classList) labelNode.classList.toggle('is-disabled', !!input.disabled);
        }
        if (usableColor && activeColorDrag !== row) setColor(row, cf.map(x => Number(value(x)) || 0));
        syncColorToggle(row, input, usableColor, enableField);
      } else if (input) {
        if (isBoxToggle) {
          input.disabled = !usable;
          if (usable) input.checked = playerBoxEnabled();
          setClass(input.closest('label'), input.checked);
          const labelNode = input.closest('label');
          if (labelNode && labelNode.classList) labelNode.classList.toggle('is-disabled', !!input.disabled);
        } else if (mtIds) {
          row.dataset.multiToggle = mtIds.join(' ');
          input.disabled = !usableToggle;
          const switches = usableToggle ? mtIds.map(id => !!value(byId(id))) : [];
          input.checked = usableToggle && switches.every(Boolean);
          input.indeterminate = !input.checked && switches.some(Boolean);
          setClass(input.closest('label'), input.checked);
          const labelNode = input.closest('label');
          if (labelNode && labelNode.classList) labelNode.classList.toggle('is-disabled', !!input.disabled);
        } else {
          input.disabled = !usable;
          const invert = !!invertedAliases[mod + '|' + label];
          row.dataset.invert = invert ? '1' : '';
          if (usable) input.checked = invert ? !value(f) : !!value(f);
          setClass(input.closest('label'), input.checked);
          const labelNode = input.closest('label');
          if (labelNode && labelNode.classList) labelNode.classList.toggle('is-disabled', !!input.disabled);
        }
      } else if (slider) {
        const editable = usable && sliderRange(slider, f);
        slider.dataset.field = editable ? f.id : '';
        if (editable && !slider.hasAttribute('data-dragging')) setSlider(slider, value(f));
        slider.style.pointerEvents = editable ? '' : 'none';
        slider.tabIndex = editable ? 0 : -1;
        slider.setAttribute('aria-disabled', String(!editable));
        markUnwired(row, !editable);
      } else if (select) {
        if (isBoxMode) {
          select.dataset.field = '';
          select.disabled = !usable;
          if (usable) setSelect(select, playerBoxModeValue());
        } else if (ms) {
          select.dataset.field = '';
          select.dataset.multiSelect = mod + '|' + label;
          row.dataset.multiSelect = mod + '|' + label;
          select.disabled = !usableMulti;
          if (usableMulti) setSelect(select, ms.read(ms.ids.map(id => value(byId(id)))));
        } else {
          select.dataset.field = usable ? f.id : '';
          select.disabled = !usable;
          if (usable) setSelect(select, value(f));
        }
        select.style.pointerEvents = select.disabled ? 'none' : '';
        select.tabIndex = select.disabled ? -1 : 0;
        select.setAttribute('aria-disabled', String(select.disabled));
      } else if (bind) {
        bind.dataset.field = usable ? f.id : '';
        if (usable && pendingKey?.control !== bind) setKey(bind, value(f));
        bind.tabIndex = usable ? 0 : -1;
        bind.setAttribute('aria-disabled', String(!usable));
        bind.style.pointerEvents = usable ? '' : 'none';
      }
      const shared = usable && sharedEdits.get(f.id);
      if (shared && shared.some(id => {
        const other = byId(id);
        return supported(other) && value(other) != null && value(other) !== value(f);
      })) row.title = sharedHints.get(shared);
    }
  }
  function applyState(s) {
    if (s?.version !== state?.version || s?.pid !== state?.pid || s?.session !== state?.session) {
      for (const [key, edit] of pendingSettings) {
        if (edit.wheel) pendingSettings.delete(key);
      }
      closeSelect();
      finishKey();
    }
    state = s;
    const connected = !!(s && s.connected);
    const offline = $('status-offline');
    const online = $('status-online');
    if (offline) { offline.textContent = 'OFFLINE'; offline.style.display = connected ? 'none' : ''; }
    if (online) {
      const selector = connected && s.host_selection;
      const source = {shared: 'shared layout', requested: 'manual selection', signature: 'matched signature'};
      const detail = selector ? 'Drip #' + selector + ' · ' + s.host_mapping + ' · ' +
        (source[s.host_selection_source] || 'unknown') : '';
      online.textContent = selector && selector !== 15 && selector !== 54 ? 'ONLINE #' + selector : 'ONLINE';
      online.title = detail;
      online.setAttribute('aria-label', detail ? 'Online, ' + detail : 'Online');
      online.style.display = connected ? '' : 'none';
    }
    const destruct = $('destruct-button');
    if (destruct) destruct.disabled = !connected;
    const profile = document.querySelector('.opendrip-profile');
    if (profile) profile.style.display = connected ? 'none' : '';
    if (s) {
      for (const mod of Object.keys(moduleOrdinal)) setModule(mod);
      $('opendrip-version').value = String(s.version);
    }
    for (const card of cards) card.inert = !s;
    $('opendrip-version').disabled = !s || connected || queued > 0;
    $('opendrip-version').title = 'Settings family. The running client detects its host layout.';
    const saved = $('opendrip-save-status');
    if (queued > 0) saved.textContent = 'Saving…';
    else if (s?.fields.some(f => f.rejected)) saved.textContent = 'Some settings were not accepted';
    else if (s?.saved) saved.textContent = s.applied ? 'Settings synced' :
      s.connected ? 'Some settings are not synced yet' : 'Saved, waiting for the client';
    else saved.textContent = '';
    updatePresets();
    updateChat();
  }
  const categoryNames = ['Combat', 'Visual', 'Movement', 'Utility', 'Options', 'Configs'];
  function fadeInElement(el, duration) {
    if (!el) return;
    el.style.display = 'block';
    if (typeof requestAnimationFrame !== 'function' || typeof getComputedStyle !== 'function') {
      el.style.opacity = '';
      return;
    }
    el.style.opacity = '0';
    const token = (el._fadeToken || 0) + 1;
    el._fadeToken = token;
    animateFrames(duration, swing, t => {
      if (el._fadeToken === token) el.style.opacity = String(t);
    }, () => {
      if (el._fadeToken === token) el.style.opacity = '';
    });
  }
  function clearSlideStyles(el) {
    el.style.height = '';
    el.style.paddingTop = '';
    el.style.paddingBottom = '';
    el.style.marginTop = '';
    el.style.marginBottom = '';
    el.style.overflow = '';
  }
  function slideTo(el, open, duration, done) {
    if (!el) return;
    const token = (el._slideToken || 0) + 1;
    el._slideToken = token;
    const currentToken = () => el._slideToken === token;
    if (typeof getComputedStyle !== 'function' || typeof requestAnimationFrame !== 'function') {
      el.style.display = open ? 'block' : 'none';
      clearSlideStyles(el);
      if (done) done();
      return;
    }
    // Cancel any animation in progress cleanly before starting the requested state.
    clearSlideStyles(el);
    const wasHidden = getComputedStyle(el).display === 'none';
    if (open) {
      if (!wasHidden) {
        // Already fully visible; nothing to animate.
        if (done) done();
        return;
      }
      el.style.display = 'block';
      const cs = getComputedStyle(el);
      const target = {
        height: el.scrollHeight,
        paddingTop: parseFloat(cs.paddingTop) || 0,
        paddingBottom: parseFloat(cs.paddingBottom) || 0,
        marginTop: parseFloat(cs.marginTop) || 0,
        marginBottom: parseFloat(cs.marginBottom) || 0,
      };
      el.style.overflow = 'hidden';
      el.style.height = '0px';
      el.style.paddingTop = '0px';
      el.style.paddingBottom = '0px';
      el.style.marginTop = '0px';
      el.style.marginBottom = '0px';
      animateFrames(duration, swing, t => {
        if (!currentToken()) return;
        el.style.height = (target.height * t) + 'px';
        el.style.paddingTop = (target.paddingTop * t) + 'px';
        el.style.paddingBottom = (target.paddingBottom * t) + 'px';
        el.style.marginTop = (target.marginTop * t) + 'px';
        el.style.marginBottom = (target.marginBottom * t) + 'px';
      }, () => {
        if (!currentToken()) return;
        clearSlideStyles(el);
        if (done) done();
      });
    } else {
      if (wasHidden) {
        if (done) done();
        return;
      }
      const current = el.getBoundingClientRect();
      const cs = getComputedStyle(el);
      const target = {
        height: current.height,
        paddingTop: parseFloat(cs.paddingTop) || 0,
        paddingBottom: parseFloat(cs.paddingBottom) || 0,
        marginTop: parseFloat(cs.marginTop) || 0,
        marginBottom: parseFloat(cs.marginBottom) || 0,
      };
      el.style.overflow = 'hidden';
      animateFrames(duration, swing, t => {
        if (!currentToken()) return;
        const k = 1 - t;
        el.style.height = (target.height * k) + 'px';
        el.style.paddingTop = (target.paddingTop * k) + 'px';
        el.style.paddingBottom = (target.paddingBottom * k) + 'px';
        el.style.marginTop = (target.marginTop * k) + 'px';
        el.style.marginBottom = (target.marginBottom * k) + 'px';
      }, () => {
        if (!currentToken()) return;
        el.style.display = 'none';
        clearSlideStyles(el);
        if (done) done();
      });
    }
  }
  function setCollapse(panel, expanded, animate = true) {
    if (!panel) return;
    const trigger = document.querySelector(`[data-bs-target="#${panel.id}"]`);
    if (trigger) trigger.setAttribute('aria-expanded', String(expanded));
    const shown = panel.classList.contains('show');
    if (shown === expanded && !panel.classList.contains('collapsing')) return;
    const token = (panel._collapseToken || 0) + 1;
    panel._collapseToken = token;
    if (!animate || typeof requestAnimationFrame !== 'function' || typeof getComputedStyle !== 'function') {
      panel.classList.remove('collapsing');
      panel.classList.add('collapse');
      panel.classList.toggle('show', expanded);
      panel.style.height = '';
      return;
    }
    panel.classList.remove('collapse', 'show');
    panel.classList.add('collapsing');
    const finish = () => {
      if (panel._collapseToken !== token) return;
      panel.classList.remove('collapsing');
      panel.classList.add('collapse');
      panel.classList.toggle('show', expanded);
      panel.style.height = '';
    };
    if (expanded) {
      panel.style.height = '0px';
      const target = panel.scrollHeight;
      void panel.offsetHeight;
      panel.style.height = target + 'px';
      later(finish, 360);
    } else {
      panel.style.height = panel.scrollHeight + 'px';
      void panel.offsetHeight;
      panel.style.height = '0px';
      later(finish, 360);
    }
  }
  function showCategory(index, animate = true, labelName) {
    closeSelect();
    document.querySelectorAll('.category-card[category]').forEach(c => {
      const selected = Number(c.getAttribute('category')) === index;
      c.classList.toggle('selected', selected);
      c.setAttribute('aria-pressed', String(selected));
    });
    let target = null;
    document.querySelectorAll('.module-container').forEach(c => {
      const selected = Number(c.getAttribute('category')) === index;
      if (selected) target = c;
      else if (animate) {
        // hide() is immediate, matching lite.js.
        c.style.display = 'none';
      } else if (!selected) c.style.display = 'none';
    });
    if (target) {
      if (animate) fadeInElement(target, 300);
      else target.style.display = 'block';
    }
    const mobile = $('mobile-category');
    if (mobile) mobile.textContent = labelName || categoryNames[index] || '';
    const mobileCategories = $('categories-mobile');
    if (mobileCategories && mobileCategories.classList.contains('show')) setCollapse(mobileCategories, false);
    sliderGeometryAll();
    if (animate && target && typeof navigator !== 'undefined' && /Android|webOS|iPhone|iPad|iPod|BlackBerry|IEMobile|Opera Mini/i.test(navigator.userAgent)) {
      scrollToElement(target, 65, 200);
    }
  }
  function scrollToElement(el, offset, duration) {
    if (typeof window === 'undefined' || !el || typeof window.scrollTo !== 'function') return;
    const start = window.scrollY || 0;
    const end = Math.max(0, el.getBoundingClientRect().top + start - offset);
    animateFrames(duration, swing, t => window.scrollTo(0, start + (end - start) * t));
  }
  function activate(element, action, label) {
    if (!element) return;
    if (!element.matches || !element.matches('button,input,a')) {
      element.tabIndex = 0;
      element.setAttribute('role', 'button');
      element.addEventListener('keydown', event => {
        if (event.target !== element || !['Enter', ' '].includes(event.key)) return;
        event.preventDefault();
        element.click();
      });
    }
    if (label) element.setAttribute('aria-label', label);
    element.addEventListener('click', action);
  }

  // Bootstrap tooltips (the official page uses Bootstrap 5 tooltips with the site's legacy tooltip CSS).
  function initTooltips() {
    if (typeof document.createElement !== 'function') return;
    const triggers = docAll('[data-bs-toggle="tooltip"]');
    for (const trigger of triggers) {
      if (tooltipEntries.has(trigger)) continue;
      let title = trigger.getAttribute('data-bs-original-title') || trigger.getAttribute('title') || '';
      if (trigger.hasAttribute('title')) trigger.setAttribute('title', '');
      if (!trigger.hasAttribute('data-bs-original-title')) trigger.setAttribute('data-bs-original-title', title);
      const entry = { tip: null, hideTimer: null };
      tooltipEntries.set(trigger, entry);
      const show = () => {
        if (entry.hideTimer) { clearTimeout(entry.hideTimer); entry.hideTimer = null; }
        if (entry.tip) return;
        const text = trigger.getAttribute('data-bs-original-title') || trigger.getAttribute('title') || '';
        if (!text) return;
        const tip = document.createElement('div');
        tip.className = 'tooltip fade bs-tooltip-top';
        tip.setAttribute('role', 'tooltip');
        tip.id = 'tooltip' + (++tooltipSeq);
        const arrow = document.createElement('div');
        arrow.className = 'tooltip-arrow';
        const inner = document.createElement('div');
        inner.className = 'tooltip-inner';
        inner.textContent = text;
        tip.appendChild(arrow);
        tip.appendChild(inner);
        document.body.appendChild(tip);
        entry.tip = tip;
        trigger.setAttribute('aria-describedby', tip.id);
        positionTooltip(tip, trigger);
        void tip.offsetWidth;
        tip.classList.add('show');
      };
      const hide = () => {
        if (!entry.tip) return;
        const tip = entry.tip;
        entry.tip = null;
        tip.classList.remove('show');
        trigger.removeAttribute('aria-describedby');
        entry.hideTimer = later(() => { if (tip.parentNode) tip.parentNode.removeChild(tip); }, 160);
      };
      trigger.addEventListener('mouseenter', show);
      trigger.addEventListener('mouseleave', hide);
      trigger.addEventListener('focusin', show);
      trigger.addEventListener('focusout', hide);
    }
  }
  function positionTooltip(tip, trigger) {
    if (typeof getComputedStyle !== 'function' || typeof window === 'undefined') return;
    const r = trigger.getBoundingClientRect();
    const tw = tip.offsetWidth, th = tip.offsetHeight;
    const sx = window.scrollX || 0, sy = window.scrollY || 0;
    const margin = 8;
    let x = r.left + sx + r.width / 2 - tw / 2;
    x = clamp(x, margin, Math.max(margin, (window.innerWidth || 0) - tw - margin));
    let placement = 'top';
    let y = r.top + sy - th;
    if (r.top - th < 0) { placement = 'bottom'; y = r.bottom + sy; }
    tip.classList.remove('bs-tooltip-top', 'bs-tooltip-bottom');
    tip.classList.add('bs-tooltip-' + placement);
    tip.style.position = 'absolute';
    tip.style.left = '0px';
    tip.style.top = '0px';
    tip.style.margin = '0px';
    tip.style.transform = `translate(${Math.round(x)}px, ${Math.round(y)}px)`;
  }

  // MDL menu open/close animation (MaterialMenu).
  function menuPlacement(menu) {
    if (menu.classList.contains('mdl-menu--top-left')) return 'top-left';
    if (menu.classList.contains('mdl-menu--top-right')) return 'top-right';
    if (menu.classList.contains('mdl-menu--bottom-left')) return 'bottom-left';
    if (menu.classList.contains('mdl-menu--unaligned')) return 'unaligned';
    return 'bottom-right';
  }
  function applyMenuClip(menu, height, width, collapsed) {
    const placement = menuPlacement(menu);
    if (placement === 'unaligned') { menu.style.clip = ''; return; }
    let clip;
    if (collapsed) {
      if (placement === 'bottom-right') clip = `rect(0 ${width}px 0 ${width}px)`;
      else if (placement === 'bottom-left') clip = `rect(0 0 0 0)`;
      else if (placement === 'top-left') clip = `rect(${height}px 0 ${height}px 0)`;
      else clip = `rect(${height}px ${width}px ${height}px ${width}px)`;
    } else {
      clip = `rect(0 ${width}px ${height}px 0)`;
    }
    menu.style.clip = clip;
  }
  function stopMenuAnimation(menu) {
    if (menu.classList) menu.classList.remove('is-animating');
  }
  function showMenu(active, event) {
    const {input, menu} = active;
    const container = menu.parentElement;
    if (!container || !container.classList) return;
    const hasLayout = typeof input.getBoundingClientRect === 'function' && typeof getComputedStyle === 'function';
    if (!hasLayout) {
      container.classList.add('is-visible');
      return;
    }
    const inputRect = input.getBoundingClientRect();
    const parentRect = input.parentElement ? input.parentElement.getBoundingClientRect() : inputRect;
    const placement = menuPlacement(menu);
    if (placement === 'bottom-left' || placement === 'unaligned') {
      container.style.left = (input.offsetLeft || inputRect.left - parentRect.left) + 'px';
      container.style.top = ((input.offsetTop || 0) + (input.offsetHeight || inputRect.height)) + 'px';
    } else if (placement === 'bottom-right') {
      container.style.right = (parentRect.right - inputRect.right) + 'px';
      container.style.top = ((input.offsetTop || 0) + (input.offsetHeight || inputRect.height)) + 'px';
    } else if (placement === 'top-left') {
      container.style.left = (input.offsetLeft || inputRect.left - parentRect.left) + 'px';
      container.style.bottom = (parentRect.bottom - inputRect.top) + 'px';
    } else {
      container.style.right = (parentRect.right - inputRect.right) + 'px';
      container.style.bottom = (parentRect.bottom - inputRect.top) + 'px';
    }
    const menuRect = menu.getBoundingClientRect();
    const menuHeight = menuRect.height || menu.offsetHeight || 0;
    const menuWidth = menuRect.width || menu.offsetWidth || 0;
    container.style.width = menuWidth + 'px';
    container.style.height = menuHeight + 'px';
    const outline = qs(container, '.mdl-menu__outline');
    if (outline) { outline.style.width = menuWidth + 'px'; outline.style.height = menuHeight + 'px'; }
    const items = qsa(menu, '.mdl-menu__item');
    const factor = 0.3 * 0.8;
    for (const item of items) {
      let delay;
      if (placement === 'top-left' || placement === 'top-right') {
        delay = menuHeight ? (menuHeight - item.offsetTop - item.offsetHeight) / menuHeight * factor : 0;
      } else {
        delay = menuHeight ? item.offsetTop / menuHeight * factor : 0;
      }
      if (item.style) item.style.transitionDelay = delay + 's';
    }
    applyMenuClip(menu, menuHeight, menuWidth, true);
    const activate = () => {
      menu.classList.add('is-animating');
      applyMenuClip(menu, menuHeight, menuWidth, false);
      container.classList.add('is-visible');
    };
    if (typeof requestAnimationFrame === 'function') requestAnimationFrame(activate); else activate();
    const cleanup = () => stopMenuAnimation(menu);
    menu.addEventListener('transitionend', cleanup, { once: true });
    later(cleanup, 400);
    // Outside click closes the menu, as in MaterialMenu.show.
    active.docClick = e => {
      if (activeSelect !== active && !active.closing) return;
      if (event && e === event) return;
      const target = e.target;
      if (menu.contains && menu.contains(target)) return;
      if (input.contains && input.contains(target)) return;
      hideMenu(active);
    };
    later(() => document.addEventListener('click', active.docClick), 0);
  }
  function hideMenu(active) {
    if (!active) return;
    if (activeSelect === active) activeSelect = null;
    const {input, menu} = active;
    const container = menu.parentElement;
    const items = qsa(menu, '.mdl-menu__item');
    for (const item of items) if (item.style) item.style.removeProperty ? item.style.removeProperty('transition-delay') : (item.style.transitionDelay = '');
    if (input && input.setAttribute) input.setAttribute('aria-expanded', 'false');
    if (active.docClick) {
      if (typeof document.removeEventListener === 'function') document.removeEventListener('click', active.docClick);
      active.docClick = null;
    }
    if (!container || !container.classList) return;
    if (typeof getComputedStyle === 'function' && typeof requestAnimationFrame === 'function') {
      const rect = menu.getBoundingClientRect();
      menu.classList.add('is-animating');
      applyMenuClip(menu, rect.height, rect.width, true);
      container.classList.remove('is-visible');
      const cleanup = () => stopMenuAnimation(menu);
      menu.addEventListener('transitionend', cleanup, { once: true });
      later(cleanup, 400);
    } else {
      container.classList.remove('is-visible');
    }
  }
  function closeSelect(restoreFocus = false) {
    if (!activeSelect) return;
    const {input} = activeSelect;
    hideMenu(activeSelect);
    if (restoreFocus && input && typeof input.focus === 'function') input.focus();
  }

  function initMdlControls() {
    for (const label of docAll('.mdl-js-switch, .mdl-js-checkbox')) {
      const input = qs(label, 'input');
      if (!input) continue;
      if (input._mdlBound) continue;
      input._mdlBound = true;
      input.addEventListener('focus', () => label.classList.add('is-focused'));
      input.addEventListener('blur', () => label.classList.remove('is-focused'));
      label.addEventListener('mouseup', () => later(() => { if (typeof input.blur === 'function') input.blur(); }, 1));
      label.classList.toggle('is-disabled', !!input.disabled);
    }
    for (const field of docAll('.mdl-textfield')) {
      const input = qs(field, 'input');
      if (!input || input._mdlBound) continue;
      input._mdlBound = true;
      input.addEventListener('focus', () => field.classList.add('is-focused'));
      input.addEventListener('blur', () => field.classList.remove('is-focused'));
    }
    for (const button of docAll('.mdl-js-button')) {
      if (button._mdlBound) continue;
      button._mdlBound = true;
      const blur = () => { if (typeof button.blur === 'function') button.blur(); };
      button.addEventListener('mouseup', blur);
      button.addEventListener('mouseleave', blur);
    }
  }

  function attachNavigation() {
    document.querySelectorAll('.category-card[category]').forEach(card => {
      const index = Number(card.getAttribute('category'));
      activate(card, event => {
        if (event && event.isDefaultPrevented && event.isDefaultPrevented()) return;
        if (event && event.preventDefault) event.preventDefault();
        showCategory(index, true, card.getAttribute('category-name'));
      }, categoryNames[index]);
    });
    for (const id of ['categories-mobile', 'navbar-mobile']) {
      const panel = $(id);
      const control = document.querySelector(`[data-bs-target="#${id}"]`);
      if (!panel || !control) continue;
      activate(control, event => {
        if (event && event.preventDefault) event.preventDefault();
        setCollapse(panel, !panel.classList.contains('show'), true);
      }, id === 'categories-mobile' ? 'Choose category' : 'Toggle navigation');
      control.setAttribute('aria-controls', id);
    }
    for (const icon of document.querySelectorAll('.module-info-icon')) {
      icon.addEventListener('click', event => { if (event && event.preventDefault) event.preventDefault(); });
    }
    const eye = document.querySelector('.visibility-icon');
    const setValuesVisible = visible => {
      document.querySelectorAll('.setting-slider-current:not(.setting-slider-current-a)').forEach(el => el.setAttribute('visible', String(visible)));
    };
    if (eye) {
      eye.setAttribute('visible', 'true');
      eye.setAttribute('aria-pressed', 'true');
      setValuesVisible(true);
      activate(eye, event => {
        if (event && event.preventDefault) event.preventDefault();
        const previous = eye.getAttribute('visible') === 'true';
        const next = !previous;
        eye.setAttribute('visible', String(next));
        eye.setAttribute('aria-pressed', String(next));
        setValuesVisible(next);
      }, 'Show all slider values');
    }
    for (const link of document.querySelectorAll('.app-header a[href], .app-body > div a[href]')) {
      const target = link.getAttribute('href');
      if (['/', '/panel', '/lite', '/configs'].includes(target)) {
        link.href = target === '/configs' ? '#configs' : '/';
        link.addEventListener('click', event => {
          if (event.ctrlKey || event.metaKey || event.shiftKey || event.altKey) return;
          event.preventDefault();
          showCategory(target === '/configs' ? 5 : 0, true);
        });
      } else if (target.startsWith('/') || link.id === 'build-lite') {
        link.href = 'https://drip.gg' + (link.id === 'build-lite' ? '/lite' : target);
        link.target = '_blank';
        link.rel = 'noopener noreferrer';
      }
    }
    const setTheme = theme => {
      document.body.setAttribute('color-theme', theme);
      const light = theme.startsWith('light');
      document.querySelectorAll('.light-mode-toggle').forEach(el => { el.style.display = light ? 'none' : ''; });
      document.querySelectorAll('.dark-mode-toggle').forEach(el => { el.style.display = light ? '' : 'none'; });
    };
    if (typeof document.cookie === 'string') {
      const saved = document.cookie.match(/(?:^|;\s*)DRP_THEME=([^;]+)/);
      if (saved) {
        try { setTheme(decodeURIComponent(saved[1])); } catch (_) {}
      }
    }
    document.querySelectorAll('.light-mode-toggle,.dark-mode-toggle,.high-contrast-toggle').forEach(control => {
      if (control.matches && control.matches('a')) control.href = '#';
      activate(control, event => {
        if (event && event.preventDefault) event.preventDefault();
        const theme = document.body.getAttribute('color-theme');
        const mode = control.classList.contains('light-mode-toggle') ? 'light' :
          control.classList.contains('dark-mode-toggle') ? 'dark' : theme.replace('-high', '');
        const contrast = control.classList.contains('high-contrast-toggle') !== theme.endsWith('-high');
        const next = mode + (contrast ? '-high' : '');
        setTheme(next);
        document.cookie = 'DRP_THEME=' + encodeURIComponent(next) + '; path=/; max-age=' + (9999 * 86400);
      });
    });
    for (const control of document.querySelectorAll('[data-bs-toggle="dropdown"]')) {
      const menu = control.nextElementSibling;
      if (!menu?.classList.contains('dropdown-menu')) continue;
      activate(control, () => control.setAttribute('aria-expanded', String(menu.classList.toggle('show'))));
      document.addEventListener('click', event => {
        if (control.contains(event.target)) return;
        if (menu.contains && menu.contains(event.target) && event.target.closest && event.target.closest('.opendrip-profile')) return;
        menu.classList.remove('show');
        control.setAttribute('aria-expanded', 'false');
      });
    }
  }

  function attach() {
    const spinner = document.querySelector('.page-loading-spinner');
    const mainContent = $('main-content');
    if (spinner) spinner.style.display = 'none';
    if (mainContent) mainContent.style.display = 'block';
    attachNavigation();
    attachPresets();
    initMdlControls();
    $('opendrip-version').addEventListener('change', e => {
      const version = e.target.value;
      queueChange(async () => { state = await api('/api/state?version=' + version); });
    });
    for (const card of cards) {
      const mod = card.getAttribute('module');
      const header = card.querySelector('[id$="-setting-header"]');
      const holder = card.querySelector('[id$="-setting-holder"]');
      const minIcon = card.querySelector('#' + mod + '-setting-header-minimize');
      const maxIcon = card.querySelector('#' + mod + '-setting-header-maximize');
      const expander = header?.querySelector('.setting-minimize') || card.querySelector('.setting-minimize');
      const title = header?.querySelector('h3 span')?.textContent.trim() || mod;
      const syncIcons = open => {
        if (minIcon) minIcon.style.display = open ? 'none' : '';
        if (maxIcon) maxIcon.style.display = open ? '' : 'none';
        if (expander) {
          expander.setAttribute('aria-expanded', String(open));
          expander.setAttribute('aria-label', `${open ? 'Collapse' : 'Expand'} ${title}`);
        }
      };
      const setOpen = open => {
        if (!holder) return;
        if (!open) {
          if (holder.contains(activeSelect?.input)) closeSelect();
          if (pendingKey && holder.contains(pendingKey.control)) finishKey();
        }
        holder.setAttribute('expanded', String(open));
        syncIcons(open);
        slideTo(holder, open, 200, () => {
          sliderGeometryAll();
          if (typeof navigator !== 'undefined' && /Android|webOS|iPhone|iPad|iPod|BlackBerry|IEMobile|Opera Mini/i.test(navigator.userAgent) && isVisible(holder)) {
            scrollToElement(holder, 105, 200);
          }
        });
      };
      if (expander && holder) {
        expander.setAttribute('aria-controls', holder.id);
        syncIcons(holder.getAttribute('expanded') === 'true' && holder.style.display !== 'none');
        activate(expander, event => {
          if (event && event.isDefaultPrevented && event.isDefaultPrevented()) return;
          if (event && event.preventDefault) event.preventDefault();
          const open = !(holder.getAttribute('expanded') === 'true');
          setOpen(open);
        }, `${holder.getAttribute('expanded') === 'true' ? 'Collapse' : 'Expand'} ${title}`);
      }
      const toggle = card.querySelector('#' + mod + '__enabled');
      if (toggle) toggle.setAttribute('aria-label', 'Enable ' + title);
      if (toggle) toggle.addEventListener('change', () => {
        const f = enabledField(mod);
        if (!f) { setCheck(toggle, !toggle.checked); return; }
        setClass(toggle.closest('label'), toggle.checked);
        save(f.id, toggle.checked ? 1 : 0);
      });
      const headerKey = card.querySelector('#' + mod + '__keybind');
      if (headerKey) activate(headerKey, event => {
        if (event && event.preventDefault) event.preventDefault();
        const f = keyField(mod);
        if (supported(f)) openKey(headerKey, f.id);
      }, 'Bind ' + title);
      for (const row of card.querySelectorAll('.module-setting')) {
        const labelEl = row.querySelector('span[module]');
        const label = labelEl?.textContent.trim() || row.id;
        const input = row.querySelector('input[type=checkbox].setting-checkbox');
        if (input) input.setAttribute('aria-label', labelEl?.title || label);
        if (input) input.addEventListener('change', () => {
          setClass(input.closest('label'), input.checked);
          if (row.dataset.boxToggle) {
            saveValues(playerBoxEnablePairs(input.checked));
            return;
          }
          if (row.dataset.colorEnable) {
            save(row.dataset.colorEnable, input.checked ? 1 : 0);
            if (input.hasAttribute && input.hasAttribute('has-toggle')) updateToggleBoxes(input);
            return;
          }
          if (row.dataset.colorIds && !row.dataset.colorEnable) {
            // Legacy rows without an independent toggle field remain checked.
            if (input.hasAttribute && input.hasAttribute('has-toggle')) updateToggleBoxes(input);
            else setCheck(input, true);
            return;
          }
          if (input.hasAttribute && input.hasAttribute('has-toggle')) updateToggleBoxes(input);
          if (row.dataset.multiToggle) {
            saveValues(row.dataset.multiToggle.split(' ').map(id => [id, input.checked ? 1 : 0]));
            return;
          }
          const id = row.dataset.field;
          if (!id) return;
          if (row.dataset.hideBit) {
            const f = byId(id);
            let mask = Number(value(f) || 0);
            const bit = Number(row.dataset.hideBit);
            mask = input.checked ? (mask | bit) : (mask & ~bit);
            save(id, mask);
            return;
          }
          save(id, row.dataset.invert ? (input.checked ? 0 : 1) : (input.checked ? 1 : 0));
        });
        const slider = row.querySelector('.setting-slider');
        if (slider) bindSlider(slider, label);
        const select = row.querySelector('input.mdl-textfield__input[readonly]');
        if (select) bindSelect(select, row, label);
        const bind = row.querySelector('.bind-button');
        if (bind) activate(bind, event => {
          if (event && event.preventDefault) event.preventDefault();
          if (row.dataset.field) openKey(bind, row.dataset.field);
        }, 'Bind ' + label);
        const swatch = row.querySelector('.color-picker-button');
        if (swatch) {
          swatch.setAttribute('aria-label', 'Edit ' + label);
          activate(swatch, event => {
            if (event && event.preventDefault) event.preventDefault();
            if (swatch.getAttribute('aria-disabled') === 'true') return;
            toggleColorPicker(row);
          });
          bindColor(row);
        }
      }
    }
    initTooltips();
    attachChat();
    showCategory(location.hash === '#configs' ? 5 : 0, false);
  }
  function updateToggleBoxes(input) {
    const id = input.id;
    for (const box of docAll('[toggle-box="' + id + '"]')) {
      const type = box.getAttribute('toggle-type');
      const pickerId = box.getAttribute('picker');
      if (type === 'checkbox' && pickerId) {
        const parent = $(pickerId.replace('__picker', '') + '__parent');
        classAdd(parent, 'module-setting');
        const picker = $(pickerId);
        if (picker) picker.style.display = 'none';
      }
      if (input.checked) {
        if (type === 'checkbox') box.style.display = '';
      } else {
        box.style.display = 'none';
      }
    }
  }
  function toggleColorPicker(row) {
    const picker = qs(row, '.color-picker');
    const swatch = qs(row, '.color-picker-button');
    if (!picker || !swatch) return;
    const visible = picker.style.display === 'block';
    if (visible) {
      classAdd(row, 'module-setting');
      picker.style.display = 'none';
      swatch.setAttribute('aria-expanded', 'false');
    } else {
      classRemove(row, 'module-setting');
      picker.style.display = 'block';
      swatch.setAttribute('aria-expanded', 'true');
    }
  }
  function bindSlider(slider, label) {
    slider.setAttribute('role', 'slider');
    slider.setAttribute('aria-label', label);
    let pointer = null;
    const bg = slider.querySelector('.setting-slider-bg');
    const updateFromPointer = e => {
      if (!slider.dataset.field) return null;
      const range = sliderRange(slider, byId(slider.dataset.field));
      if (!range) return null;
      if (!bg || typeof bg.getBoundingClientRect !== 'function') return null;
      const r = bg.getBoundingClientRect();
      const width = jqWidth(bg) || r.width || 1;
      const t = clamp((e.clientX - r.left) / width, 0, 1);
      const min = Number(slider.getAttribute('min'));
      const max = Number(slider.getAttribute('max'));
      const decimals = Number(slider.getAttribute('decimals') || 0);
      const next = Number((min + t * (max - min)).toFixed(decimals));
      const valid = clamp(next, range.min, range.max);
      const text = valid.toFixed(decimals);
      slider.setAttribute('data-val', text);
      const fg = slider.querySelector('.setting-slider-fg');
      if (fg) fg.style.width = (t * 100 < 4 ? 4 : t * 100) + '%';
      qsa(slider, '.setting-slider-current-value').forEach(x => { x.textContent = text; });
      sliderGeometry(slider, t);
      return valid;
    };
    const finishDrag = (e, saveIt) => {
      if (pointer === null || (e && e.pointerId !== undefined && e.pointerId !== pointer)) return;
      pointer = null;
      slider.removeAttribute('data-dragging');
      slider.setAttribute('dragging', 'false');
      const valueNow = saveIt ? updateFromPointer(e) : null;
      if (valueNow !== null && slider.dataset.field) save(slider.dataset.field, valueNow);
      else setSlider(slider, value(byId(slider.dataset.field)));
    };
    if (bg) {
      bg.addEventListener('pointerdown', e => {
        if (!slider.dataset.field || pointer !== null || e.button !== 0) return;
        if (e.preventDefault) e.preventDefault();
        pointer = e.pointerId;
        slider.setAttribute('data-dragging', '');
        slider.setAttribute('dragging', 'true');
        if (typeof bg.setPointerCapture === 'function') {
          try { bg.setPointerCapture(pointer); } catch (_) {}
        }
        updateFromPointer(e);
      });
      bg.addEventListener('pointermove', e => { if (pointer !== null && e.pointerId === pointer) updateFromPointer(e); });
      for (const ev of ['pointerup', 'pointercancel', 'lostpointercapture']) {
        bg.addEventListener(ev, e => finishDrag(e, ev === 'pointerup'));
      }
    }
    // Keep the preview through polling. A later drag, preset, keypress or
    // session change supersedes it before the 500 ms debounce can commit.
    slider.addEventListener('wheel', e => {
      const id = slider.dataset.field;
      const range = sliderRange(slider, byId(id));
      if (!range) return;
      if (e.preventDefault) e.preventDefault();
      const {min, max, step} = range;
      const current = Number(slider.getAttribute('data-val') || min);
      const dir = (e.deltaY !== undefined ? e.deltaY : -(e.wheelDelta || 0)) < 0 ? -1 : 1;
      const next = range.atFraction(clamp((current + dir * step - min) / ((max - min) || 1), 0, 1));
      const key = settingKey(state.version, id);
      const previous = pendingSettings.get(key);
      if (previous?.wheel) clearTimeout(previous.timer);
      const edit = {value: next, wheel: true};
      pendingSettings.set(key, edit);
      setSlider(slider, next);
      edit.timer = later(() => {
        if (pendingSettings.get(key) !== edit) return;
        pendingSettings.delete(key);
        if (slider.dataset.field === id) save(id, next);
      }, 500);
    }, { passive: false });
    slider.addEventListener('keydown', e => {
      const range = sliderRange(slider, byId(slider.dataset.field));
      if (!range) return;
      const {min, max, step} = range;
      const current = Number(slider.dataset.val || min);
      const next = {Home: min, End: max, ArrowUp: current + step, ArrowRight: current + step,
        ArrowDown: current - step, ArrowLeft: current - step}[e.key];
      if (next === undefined) return;
      e.preventDefault();
      save(slider.dataset.field, range.atFraction(Math.max(0, Math.min(1, (next - min) / ((max - min) || 1)))));
    });
  }
  function bindSelect(input, row, label) {
    input.setAttribute('aria-label', label);
    input.setAttribute('aria-haspopup', 'listbox');
    input.setAttribute('aria-expanded', 'false');
    const menu = row.querySelector('.mdl-menu');
    if (!menu) return;
    menu.id = input.id + '-choices';
    menu.setAttribute('role', 'listbox');
    menu.setAttribute('aria-label', label);
    input.setAttribute('aria-controls', menu.id);
    for (const option of menu.querySelectorAll('.mdl-menu__item')) option.setAttribute('role', 'option');
    input.addEventListener('click', event => {
      if (input.disabled) return;
      if (activeSelect?.input === input) { closeSelect(true); return; }
      openSelect(input, row, event, false);
    });
    input.addEventListener('keydown', e => {
      if (!['Enter', ' ', 'ArrowDown', 'ArrowUp'].includes(e.key)) return;
      e.preventDefault();
      openSelect(input, row, e, true);
    });
    menu.addEventListener('click', e => {
      const option = e.target.closest ? e.target.closest('.mdl-menu__item:not([hidden])') : null;
      if (option && activeSelect?.menu === menu) chooseOption(option);
    });
    menu.addEventListener('keydown', e => {
      if (activeSelect?.menu !== menu) return;
      const options = [...menu.querySelectorAll('.mdl-menu__item:not([hidden])')];
      const index = options.indexOf(e.target);
      if (e.key === 'Tab') { closeSelect(true); return; }
      const next = {ArrowDown: (index + 1) % options.length, ArrowUp: (index + options.length - 1) % options.length,
        Home: 0, End: options.length - 1}[e.key];
      if (next !== undefined) { e.preventDefault(); options[next].focus(); }
      if (['Enter', ' '].includes(e.key)) { e.preventDefault(); chooseOption(e.target); }
      if (e.key === 'Escape') { e.preventDefault(); closeSelect(true); }
    });
  }
  function openSelect(input, row, event, focusOption = false) {
    if (!input || input.disabled) return;
    const previous = activeSelect;
    if (previous) hideMenu(previous);
    const multi = multiSelect[row.dataset.multiSelect];
    const composite = row.dataset.compositeSelect === 'player-esp|Box mode';
    if (!row.dataset.field && !multi && !composite) return;
    const menu = row.querySelector('.mdl-menu');
    if (!menu) return;
    const current = document.querySelector('label[for="' + input.id + '"]')?.getAttribute('data-val') ?? '';
    const options = [...menu.querySelectorAll('.mdl-menu__item')];
    for (const option of options) {
      const choice = Number(option.dataset.val);
      const values = multi?.write(choice);
      option.hidden = composite ? !boxModeChoiceAccepted(choice) :
        multi ? !multi.ids.every((id, index) => accepts(byId(id), Number(values[index]))) :
        !accepts(byId(row.dataset.field), choice);
      option.setAttribute('aria-selected', String(option.dataset.val === current));
    }
    const focus = options.find(o => !o.hidden && o.dataset.val === current) || options.find(o => !o.hidden);
    if (!focus) return;
    const active = {input, row, menu, multi, closing: false, docClick: null};
    activeSelect = active;
    if (input.setAttribute) input.setAttribute('aria-expanded', 'true');
    if (focusOption && typeof focus.focus === 'function') focus.focus({preventScroll: true});
    showMenu(active, event);
  }
  function chooseOption(option) {
    if (!activeSelect) return;
    const active = activeSelect;
    const {input, row, multi} = active;
    const choice = Number(option.dataset.val);
    setSelect(input, choice);
    if (row.dataset.compositeSelect === 'player-esp|Box mode') {
      const pairs = playerBoxModePairs(choice);
      if (pairs) {
        rememberBoxMode(state.version, choice);
        saveValues(pairs);
      }
    } else if (multi) {
      const values = multi.write(choice);
      saveValues(multi.ids.map((id, index) => [id, values[index]]));
    } else save(row.dataset.field, choice);
    active.closing = true;
    activeSelect = null;
    if (input.setAttribute) input.setAttribute('aria-expanded', 'false');
    later(() => hideMenu(active), 150);
  }
  function finishKey() {
    if (!pendingKey) return null;
    const {id, control} = pendingKey;
    pendingKey = null;
    const attr = control.getAttribute ? control.getAttribute('data-val') : null;
    control.textContent = keyName(attr == null ? (value(byId(id)) || 0) : attr);
    if (control.removeAttribute) control.removeAttribute('data-listening');
    return id;
  }
  function openKey(control, fieldId) {
    const same = pendingKey?.control === control;
    finishKey();
    if (same) return;
    pendingKey = {id: fieldId, control};
    if (control.setAttribute) control.setAttribute('data-listening', '');
    control.textContent = 'Press a key';
    if (typeof control.focus === 'function') control.focus({preventScroll: true});
  }
  function captureKey(vk) {
    if (!pendingKey) return;
    const {id, control} = pendingKey;
    pendingKey = null;
    setKey(control, vk);
    if (control.removeAttribute) control.removeAttribute('data-listening');
    save(id, vk);
  }
  function bindColor(row) {
    const picker = row.querySelector('.color-picker');
    if (!picker) return;
    const swatch = row.querySelector('.color-picker-button');
    if (swatch) {
      swatch.setAttribute('aria-controls', picker.id);
      swatch.setAttribute('aria-expanded', 'false');
    }
    function saveColor(rgb) {
      const ids = (row.dataset.colorIds || '').split(' ').filter(Boolean);
      if (ids.length !== 3 || !ids.every(id => supported(byId(id)))) return;
      const pairs = ids.map((id, index) => [id, rgb[index]]);
      // Only picker edits share box RGB with the CPU skeleton (+0x27c).
      // Presets can restore distinct channels and GPU skeleton colors.
      if ((playerBox.worldRgb.includes(ids[0]) || playerBox.screenRgb.includes(ids[0])) &&
          playerBox.cpuSkeletonRgb.every(id => supported(byId(id)))) {
        playerBox.cpuSkeletonRgb.forEach((id, index) => pairs.push([id, rgb[index]]));
      }
      saveValues(pairs);
    }
    const surface = picker.querySelector('.color-picker-inner');
    if (surface) {
      let gesture = null;
      const update = e => {
        const hsl = readHsl(row);
        const r = surface.getBoundingClientRect();
        const w = r.width || 1, h = r.height || 1;
        const x = clamp((e.clientX - (r.left || 0)) / w, 0, 1);
        const y = clamp((e.clientY - (r.top || 0)) / h, 0, 1);
        const rgb = applyHsl(row, [hsl[0], x, 1 - y]).map(v => v);
        return {rgb, hsl: [hsl[0], x, 1 - y]};
      };
      surface.addEventListener('pointerdown', e => {
        if (gesture || e.button !== 0) return;
        if (e.preventDefault) e.preventDefault();
        const start = readHsl(row);
        gesture = {id: e.pointerId, start, row, last: null};
        activeColorDrag = row;
        if (typeof surface.setPointerCapture === 'function') {
          try { surface.setPointerCapture(e.pointerId); } catch (_) {}
        }
        gesture.last = update(e);
      });
      surface.addEventListener('pointermove', e => {
        if (gesture?.id === e.pointerId && gesture.row === row) gesture.last = update(e);
      });
      const finish = e => {
        if (!gesture || gesture.row !== row) return;
        if (e.pointerId !== undefined && e.pointerId !== gesture.id) return;
        const done = gesture;
        gesture = null;
        activeColorDrag = null;
        if (e.type === 'pointerup') {
          saveColor(update(e).rgb);
        } else {
          applyHsl(row, done.start);
        }
      };
      for (const ev of ['pointerup', 'pointercancel', 'lostpointercapture']) surface.addEventListener(ev, finish);
    }
    const hueSlider = picker.querySelector('.hue-slider');
    const hueSurface = hueSlider || picker.querySelector('.hue-slider-bg');
    const hueBg = picker.querySelector('.hue-slider-bg');
    if (hueSurface) {
      let gesture = null;
      const update = e => {
        const hsl = readHsl(row);
        const bounds = hueBg ? hueBg.getBoundingClientRect() : hueSurface.getBoundingClientRect();
        const ref = hueSurface.getBoundingClientRect();
        const h = ref.height || 1;
        const y = clamp((e.clientY - (ref.top || 0)) / h, 0, 1);
        const rgb = applyHsl(row, [y, hsl[1], hsl[2]]);
        return {rgb, hsl: [y, hsl[1], hsl[2]]};
      };
      hueSurface.addEventListener('pointerdown', e => {
        if (gesture || e.button !== 0) return;
        const bounds = hueBg ? hueBg.getBoundingClientRect() : hueSurface.getBoundingClientRect();
        const x = e.clientX - (bounds.left || 0), y = e.clientY - (bounds.top || 0);
        if (x < 0 || y < 0 || x > bounds.width || y > bounds.height) return;
        if (e.preventDefault) e.preventDefault();
        const start = readHsl(row);
        gesture = {id: e.pointerId, start, row, last: null};
        activeColorDrag = row;
        if (typeof hueSurface.setPointerCapture === 'function') {
          try { hueSurface.setPointerCapture(e.pointerId); } catch (_) {}
        }
        gesture.last = update(e);
      });
      hueSurface.addEventListener('pointermove', e => {
        if (gesture?.id === e.pointerId && gesture.row === row) gesture.last = update(e);
      });
      const finish = e => {
        if (!gesture || gesture.row !== row) return;
        if (e.pointerId !== undefined && e.pointerId !== gesture.id) return;
        const done = gesture;
        gesture = null;
        activeColorDrag = null;
        if (e.type === 'pointerup') {
          saveColor(update(e).rgb);
        } else {
          applyHsl(row, done.start);
        }
      };
      for (const ev of ['pointerup', 'pointercancel', 'lostpointercapture']) hueSurface.addEventListener(ev, finish);
    }
  }
  async function api(path, body) {
    const r = await fetch(path, {cache:'no-store', ...(body !== undefined ? {method:'PUT', headers:{'Content-Type':'text/plain'}, body} : {})});
    const t = await r.text();
    let d; try { d = JSON.parse(t); } catch (_) { throw Error(t || ('HTTP ' + r.status)); }
    if (!r.ok) throw Error(d.error || ('HTTP ' + r.status));
    return d;
  }
  function queueChange(change) {
    ++queued;
    ++stateTicket;
    applyState(state);
    saves = saves.then(change).catch(error => toast(error.message || '保存失败')).finally(() => {
      --queued;
      applyState(state);
    });
    return saves;
  }
  function save(id, val) {
    // Only manual edits fan out. Older presets can hold distinct per-layer values.
    const targets = sharedEdits.get(id);
    if (targets) {
      return saveValues(targets.filter(target => supported(byId(target))).map(target => [target, val]));
    }
    return saveValues([[id, val]]);
  }
  function saveValues(pairs) {
    if (!state || !pairs.length || !pairs.every(([id, val]) => accepts(byId(id), Number(val)))) return;
    const {pid, session, version} = state;
    const entries = pairs.map(([id, val]) => [settingKey(version, id), {value: Number(val)}]);
    const body = [pid + ' ' + session + ' ' + version,
                  ...pairs.map(([id, val]) => id + ' ' + Number(val))].join('\n');
    for (const [key, setting] of entries) pendingSettings.set(key, setting);
    return queueChange(async () => {
      try {
        applyState(await api('/api/settings', body));
      } finally {
        for (const [key, setting] of entries) {
          if (pendingSettings.get(key) === setting) pendingSettings.delete(key);
        }
      }
    });
  }
  const presetStorage = 'opendrip.presets.';
  const presetColors = new Set([...Object.values(colorAliases).flat(), ...playerBox.screenRgb, ...playerBox.cpuSkeletonRgb]);
  let presetVersion, presets = [], editingPreset = null, deletingPreset = null;

  function currentPresetValues() {
    return state.fields.flatMap(field => {
      const current = value(field);
      return current != null && accepts(field, Number(current)) ? [[field.id, Number(current)]] : [];
    });
  }
  function updatePresets(force = false) {
    $('new-config-open').disabled = !state || queued > 0;
    if (!force && presetVersion === state?.version) return;
    presetVersion = state?.version;
    $('local-config-dialog').close();
    $('local-config-delete').close();
    try {
      const stored = JSON.parse(localStorage.getItem(presetStorage + presetVersion) || '[]');
      presets = Array.isArray(stored) ? stored : [];
    } catch (_) { presets = []; }
    renderPresets();
  }
  function renderPresets() {
    $('local-configs').querySelectorAll('[data-preset]').forEach(node => node.remove());
    for (const item of presets) {
      const card = $('local-config-card').content.firstElementChild.cloneNode(true);
      card.dataset.preset = item.id;
      card.querySelector('.config-title').textContent = item.name;
      card.querySelector('.config-title').title = item.name;
      card.querySelector('.config-description').textContent = item.description;
      card.querySelector('.config-description').title = item.description;
      const category = card.querySelector('.preset-category');
      category.textContent = item.blatant ? 'Blatant' : 'Legit';
      category.classList.add(item.blatant ? 'config-category-blatant' : 'config-category-legit');
      const time = card.querySelector('time');
      time.dateTime = item.updated;
      time.textContent = new Date(item.updated).toLocaleDateString();
      card.querySelector('[data-action="colors"]').disabled = !item.values.some(([id]) => presetColors.has(id));
      $('local-config-add').before(card);
    }
  }
  function persistPresets(next, status) {
    try {
      localStorage.setItem(presetStorage + presetVersion, JSON.stringify(next));
    } catch (_) {
      status.textContent = 'Could not save configs in this browser.';
      return false;
    }
    presets = next;
    renderPresets();
    return true;
  }
  function openPreset(item) {
    if (!state || queued) return;
    editingPreset = item;
    $('local-config-form').reset();
    $('local-config-error').textContent = '';
    $('local-config-heading').textContent = item ? 'Edit config' : 'Create a new config';
    $('new-config-create').textContent = item ? 'Update' : 'Create';
    $('new-config-name').value = item?.name || '';
    $('new-config-name').setCustomValidity('');
    $('new-config-description').value = item?.description || '';
    $('new-config-category').checked = item?.blatant || false;
    $('local-config-update-values').hidden = !item;
    $('local-config-dialog').showModal();
  }
  function applyPreset(item, colorsOnly) {
    if (!state || queued) return;
    const entries = item.values.filter(([id, setting]) => {
      const field = byId(id);
      if ((colorsOnly && !presetColors.has(id)) || !accepts(field, setting)) return false;
      const current = value(field);
      return current == null || Number(current) !== setting || (field.saved && Number(field.desired) !== setting);
    });
    const stage = ([id, setting]) => id.endsWith('.enabled') || id === 'options.inputs_enabled' ? (setting ? 2 : 0) : 1;
    entries.sort((left, right) => stage(left) - stage(right));
    if (entries.length) saveValues(entries);
    else toast('The selected values match the current settings.');
  }
  function attachPresets() {
    $('new-config-open').addEventListener('click', () => openPreset(null));
    $('new-config-name').addEventListener('input', event => event.target.setCustomValidity(''));
    $('local-config-form').addEventListener('submit', event => {
      event.preventDefault();
      if (!state || queued) return;
      const nameInput = $('new-config-name');
      const name = nameInput.value.trim();
      if (!name) {
        nameInput.setCustomValidity('Enter a config name.');
        nameInput.reportValidity();
        return;
      }
      const values = editingPreset && !$('local-config-resnapshot').checked ? editingPreset.values : currentPresetValues();
      const status = $('local-config-error');
      if (!values.length) { status.textContent = 'Set a parameter before creating a config.'; return; }
      const record = {id: editingPreset?.id || crypto.randomUUID(), name, description: $('new-config-description').value.trim(),
        blatant: $('new-config-category').checked, values, updated: new Date().toISOString()};
      const next = editingPreset ? presets.map(item => item.id === record.id ? record : item) : [...presets, record];
      if (persistPresets(next, status)) $('local-config-dialog').close();
    });
    $('local-configs').addEventListener('click', event => {
      const control = event.target.closest('[data-action]');
      if (!control || !state || queued) return;
      const item = presets.find(config => config.id === control.closest('[data-preset]').dataset.preset);
    if (!item) return;
      const action = control.dataset.action;
      if (action === 'edit') openPreset(item);
      else if (action === 'delete') {
        deletingPreset = item.id;
        $('local-config-delete-error').textContent = '';
        $('local-config-delete-message').textContent = `Delete “${item.name}” from this browser?`;
        $('local-config-delete').showModal();
      } else applyPreset(item, action === 'colors');
    });
    $('local-config-delete-form').addEventListener('submit', event => {
      event.preventDefault();
      if (persistPresets(presets.filter(item => item.id !== deletingPreset), $('local-config-delete-error'))) {
        $('local-config-delete').close();
      }
    });
    document.querySelectorAll('.local-config-dialog [data-close]').forEach(button => {
      button.addEventListener('click', () => button.closest('dialog').close());
    });
    window.addEventListener('storage', event => {
      if (event.key === presetStorage + presetVersion) updatePresets(true);
    });
  }
  function chatContext() {
    if (!state?.connected || !byId('chat.enabled')?.value || !byId('chat.local_messages')?.value) return null;
    return state.pid + ' ' + state.session;
  }
  function updateChat() {
    const enabled = byId('chat.local_messages');
    const toggle = $('opendrip-local-chat');
    if (!toggle) return;
    toggle.disabled = !supported(enabled);
    setCheck(toggle, value(enabled));
    const context = chatContext();
    $('opendrip-chat-open').disabled = !context;
    $('opendrip-chat-send').disabled = !context || chatSending;
    if (context !== displayedChatSession) {
      displayedChatSession = context;
      $('opendrip-chat-messages').replaceChildren();
      $('opendrip-chat-text').value = '';
      $('opendrip-chat-status').textContent = context ? '' : '本地聊天当前不可用';
    }
  }
  async function refreshChat() {
    const context = chatContext();
    if (!context || chatReading || chatSending || !$('opendrip-chat-dialog').open) return;
    chatReading = true;
    const output = $('opendrip-chat-messages');
    const status = $('opendrip-chat-status');
    try {
      const reply = await api('/api/chat', context + '\n');
      if (context !== chatContext() || !$('opendrip-chat-dialog').open) return;
      const follow = output.scrollHeight - output.scrollTop - output.clientHeight < 8;
      const rows = reply.messages.map(message => {
        const row = document.createElement('div');
        row.textContent = message.source + ' · ' + message.text;
        return row;
      });
      const lines = [...output.children];
      if (rows.length !== lines.length || rows.some((row, index) => row.textContent !== lines[index].textContent)) {
        output.replaceChildren(...rows);
        if (follow) output.scrollTop = output.scrollHeight;
      }
      if (status.dataset.readError) {
        delete status.dataset.readError;
        status.textContent = '';
      }
    } catch (error) {
      if (context === chatContext()) {
        status.dataset.readError = '1';
        status.textContent = error.message;
      }
    } finally {
      chatReading = false;
    }
  }
  function attachChat() {
    const dialog = $('opendrip-chat-dialog');
    const toggle = $('opendrip-local-chat');
    if (!dialog || !toggle) return;
    const input = $('opendrip-chat-text');
    const status = $('opendrip-chat-status');
    toggle.addEventListener('change', () => save('chat.local_messages', toggle.checked));
    $('opendrip-chat-open').addEventListener('click', () => {
      dialog.showModal();
      input.focus();
      refreshChat();
    });
    $('opendrip-chat-close').addEventListener('click', () => dialog.close());
    $('opendrip-chat-form').addEventListener('submit', async event => {
      event.preventDefault();
      const context = chatContext();
      if (!context || chatSending) return;
      const message = input.value.trim();
      if (!message || new TextEncoder().encode(message).length > 127) {
        status.textContent = '请输入 1–127 个 UTF-8 字节';
        return;
      }
      chatSending = true;
      updateChat();
      try {
        await api('/api/chat', context + '\n' + message);
        if (context === chatContext() && input.value.trim() === message) input.value = '';
        status.textContent = '';
      } catch (error) {
        if (context === chatContext()) status.textContent = error.message;
      } finally {
        chatSending = false;
        updateChat();
        refreshChat();
      }
    });
    setInterval(refreshChat, 1000);
  }
  async function refresh() {
    if (queued) return;
    const ticket = ++stateTicket;
    try {
      const next = await api('/api/state');
      if (ticket === stateTicket) applyState(next);
    } catch (_) {
      if (ticket === stateTicket && state) applyState({...state, connected:false});
    }
  }
  function toast(text) {
    let t = $('opendrip-toast');
    if (!t) { t = document.createElement('div'); t.id = 'opendrip-toast'; t.style.cssText = 'position:fixed;left:50%;bottom:24px;transform:translateX(-50%);background:#28182d;border:1px solid #674172;color:#eddaef;border-radius:9px;padding:11px 20px;font-size:12px;z-index:120'; document.body.append(t); }
    t.textContent = text; clearTimeout(toast.timer); toast.timer = setTimeout(() => t.remove(), 2200);
  }
  document.addEventListener('click', e => {
    if (pendingKey && !(pendingKey.control.contains && pendingKey.control.contains(e.target))) finishKey();
  });
  document.addEventListener('keyup', e => {
    if (!pendingKey) return;
    if (e.code in KEY_TO_VIRTUAL_KEY) {
      captureKey(KEY_TO_VIRTUAL_KEY[e.code]);
    }
  });
  document.addEventListener('mouseup', e => {
    if (!pendingKey) return;
    if (e.button === 1) { if (e.preventDefault) e.preventDefault(); captureKey(4); }
    else if (e.button === 3) { if (e.preventDefault) e.preventDefault(); captureKey(5); }
    else if (e.button === 4) { if (e.preventDefault) e.preventDefault(); captureKey(6); }
  });
  document.addEventListener('auxclick', e => {
    if (pendingKey && e.button === 1) { if (e.preventDefault) e.preventDefault(); captureKey(4); }
  });
  document.addEventListener('keydown', e => {
    if (pendingKey) {
      if (/^F([1-9]|1[0-2])$/.test(e.key) || e.key === "'") {
        if (e.preventDefault) e.preventDefault();
      }
      return;
    }
    if (e.key === 'Escape') {
      if (activeSelect) {
        if (e.preventDefault) e.preventDefault();
        closeSelect(true);
      }
    }
  }, true);
  attach();
  applyState(null);
  refresh();
  setInterval(() => { if (!document.hidden) refresh(); }, 2000);
})();
