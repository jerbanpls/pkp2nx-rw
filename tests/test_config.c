// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/config.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int failures;
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "line %d failed %s\n", __LINE__, #expr); \
    ++failures; \
} } while (0)

#include <o2n/log.h>
#include <o2n/upscale.h>
#include <sys/stat.h>
#include <unistd.h>

static O2nGameInfo game;
static O2nPatch plan[O2N_PATCH_USE_MAX];
static const char profile[] =
    "title_id = 0x0100000000000123\n"
    "name = Synthetic profile\n"
    "option = quality on Extra detail\n"
    "note = quality Sample label\n"
    "option = up:sharp off Sharpen\n"
    "option = up:fsr1 on Upscale\n"
    "upscale = up\n"
    "scene_upscale = on\n"
    "scene_fxaa = @quality on\n"
    "patch = @quality main+0x40 0x0 0x1 sample\n"
    "code = cave+0x0 0x42\n"
    "size_step = 32x18\n"
    "scene_aim = 85\n"
    "scene_size = main+0x10 0x0 0x0 handheld.w\n"
    "scene_size = main+0x14 0x0 0x0 docked.h\n"
    "scene_size = main+0x18 0x0 0x0 live.lo\n"
    "scene_size = main+0x1c 0x0 0x0 live.hi\n"
    "scene_size = main+0x20 0x0 0x0 interval\n"
    "scene_size = main+0x24 0x52a84e08 0x52a00008 fpsf\n"
    "memory = real\n"
    "lazy_heap_mib = 4096\n"
    "lazy_chunk_kib = 128\n"
    "lazy_alias = off\n"
    "zram_pools = off\n"
    "gpu_map_headroom_mib = 256\n"
    "gpu_map_quick = on\n"
    "zram_hot_backoff = on\n"
    "shader_prefetch_mib = 8\n"
    "reclaim_urgent_below_mib = 128\n"
    "memory_wait_wake = on\n"
    "handheld_clocks = memory_1600\n"
    "romfs_hide = movies/sample\n"
    "language = en-US\n"
    "stall_dump = main+0x4 x22:0x10\n"
    "stall_samples = 10 20\n"
    "nvn_discard_pool = 2\n"
    "gpu_barrier_l2 = alternate\n"
    "gpu_bind_cache = on\n"
    "gpu_gs_fold = alternate\n"
    "lock_spin = alternate\n"
    "nvn_command_ask = spill\n"
    "nvn_command_min = 2048\n"
    "present_pacing = on\n"
    "gpu_swapchain_images = 3\n"
    "gpu_clear_skip = off\n"
    "gpu_async_submit = off\n"
    "gpu_sync_ahead = alternate\n"
    "gpu_frame_ahead = on\n"
    "gpu_render_condition = off\n"
    "gpu_tiled_cache = on\n"
    "gpu_cached_pools = cached\n"
    "gpu_uncached_pools = cached\n"
    "gpu_max_anisotropy = 4\n"
    "texture_size = 512\n"
    "ram_compression = on\n"
    "render = 960x540\n"
    "dynamic_floor = 640x360\n"
    "dynamic = on\n"
    "gpu_ordered_dither = flat\n"
    "gpu_timestamps = raw\n"
    "gpu_bisect = 0000000000000001,0000000000000002\n"
    "gpu_bisect_ms = 500\n"
    "gpu_skip = 0000000000000003\n"
    "gpu_marks = on\n"
    "fourth_core = service\n"
    "vibration_gain = 150\n"
    "local_comm_id = 123456789abcdef0\n"
    "online_events = on\n"
    "event = 2026-01-01 2026-01-10 Example\n"
    "gpu_readback = on\n"
    "gpu_passthrough_test = on\n"
    "zalias_probe = on\n"
    "gpu_present_wait = game\n"
    "gpu_serialize = lists\n"
    "gpu_zcull = main\n"
    "gpu_target_barrier = alternate\n"
    "gpu_l2_wait = lists\n"
    "gpu_list_split = off\n"
    "gpu_kick_split = on\n"
    "gpu_dry_fence = off\n"
    "gpu_replay_rare = off\n"
    "game_log = main+0x80 0x0 name\n"
    "probe = main+0x84 0x0 entry\n"
    "probe_if = main+0x84 x1 == 0x1\n"
    "probe_values = main+0x84 x1\n"
    "present_gate = main+0x90 0x0 w1 max2\n"
    "present_gate_keep = 0000000000000004\n"
    "frame_steps = main+0x94 0x0 x3 max3\n"
    "scene_gpu_time = main+0x98 0x0 x4 over 95.0/3 under 80.0/15 hold 85.0\n"
    "shader_swap = @quality 0000000000000005 0000000000000006\n"
    "shader_depth_off = 0000000000000007\n"
    "caller_priority = own\n";
static const char settings[] =
    "# synthetic\n"
    "; ignored\n"
    "\n"
    "  version  = 3\n"
    "log_level=debug\n"
    "svc_trace = first\n"
    "ipc_trace=all\n"
    "boot_stop = map\n"
    "retry_stop=7\n"
    "overlay=on\n"
    "video_capture=on\n"
    "system_language=off\n"
    "fps_limit=30\n"
    "fps_limit = 45\n"
    "custom_picture=on\n"
    "render=1024x576\n"
    "upscaling=sharp\n"
    "dynamic=off\n"
    "dynamic_floor=512x288\n"
    "texture_size=256\n"
    "ram_compression=on\n"
    "loading_screen=dark\n"
    "extra_memory=on\n"
    "romfs_read_ahead=on\n"
    "gpu_pool_premap=on\n"
    "frame_gen=on\n"
    "fourth_core=service\n"
    "fan=cool\n"
    "online_events=on\n"
    "clock_date=2024-02-29\n"
    "cloud_host=demo.invalid\n"
    "cloud_time_port=1234\n"
    "docked_output=1080\n"
    "diagnostics=on\n"
    "draw_timing=on\n"
    "gpu_timing=off\n"
    "draw_dump_sticks=on\n"
    "option=detail on\n"
    "option=detail off\n"
    "unknown=stored\n";

static void put(const char *path, const char *text)
{
    FILE *file = fopen(path,"w");
    if (!file || fputs(text,file)<0 || fclose(file)) exit(2);
}

static void benchmark(void)
{
    /* The runtime reads game.ini but only writes settings.ini. */
    FILE *fp = fopen("game.ini","w");
    if (!fp) exit(2);
    fputs(profile,fp);
    for (unsigned i=0; i<400; ++i)
        fprintf(fp,"patch = main+0x%x 0x0 0x1 synthetic setting %u\n",4096+4*i,i);
    while (ftell(fp)+65<51200) fputs("# sample comment for the synthetic configuration profile\n",fp);
    fputc('#',fp);
    while (ftell(fp)<51199) fputc(' ',fp);
    fputc('\n',fp);
    if (fclose(fp)) exit(2);
    O2nConfig cfg;
    put("input.ini",settings);
    if (!o2n_config_load(&cfg,"input.ini")) exit(2);
    clock_t start=clock();
    for (unsigned i=0; i<1200; ++i)
        if (!o2n_profile_load(&game,"game.ini") || game.patch_count!=401) exit(2);
    clock_t loaded=clock();
    for (unsigned i=0; i<1200; ++i)
        if (!o2n_config_save(&cfg,"settings.ini")) exit(2);
    clock_t saved=clock();
    printf("load %.2f save %.2f per second\n",1200.0*CLOCKS_PER_SEC/(loaded-start),
           1200.0*CLOCKS_PER_SEC/(saved-loaded));
}

static void preferences(void)
{
    O2nConfig c, back;
    CHECK(o2n_config_load(&c,"missing.ini"));
    CHECK(!c.chosen && c.log_level==O2N_LOG_OFF && c.boot_stop==O2N_STOP_RUN);
    CHECK(c.system_language && c.dynamic && c.fps_limit==30 && !c.retry_stop);
    CHECK(c.loading_screen==O2N_LOADING_DITTO);
    CHECK(c.render.w==1280 && c.render.h==720 && c.floor.w==640 && c.floor.h==360);
    CHECK(c.cloud_time_port==8080 && !c.cloud_host[0] && !c.option_count);
    CHECK(!strcmp(o2n_setting_word(O2N_WORDS_LOG_LEVEL,2),"debug") &&
          !strcmp(o2n_setting_word(O2N_WORDS_LOG_LEVEL,-1),"off") &&
          !strcmp(o2n_setting_word(O2N_WORDS_LOG_LEVEL,-2),"?") &&
          !strcmp(o2n_setting_word(O2N_WORDS_BOOT_STOP,1),"map"));
    CHECK(!strcmp(o2n_setting_word(O2N_WORDS_TRACE,O2N_TRACE_ALL),"all"));
    uint32_t date;
    CHECK(o2n_parse_date("2024-02-29",&date) && date==20240229);
    CHECK(!o2n_parse_date("2023-02-29",&date) && !o2n_parse_date("2025-02-30",&date));
    put("settings.ini",settings);
    CHECK(o2n_config_load(&c,"settings.ini"));
    CHECK(c.log_level==2 && c.svc_trace==1 && c.ipc_trace==2 && c.boot_stop==1);
    CHECK(c.retry_stop==7 && c.overlay && c.video_capture && !c.system_language);
    CHECK(c.fps_limit==45 && c.render.w==1024 && c.render.h==576);
    CHECK(!strcmp(c.upscaling,"sharp") && !c.dynamic && c.chosen==O2N_CHOSE_ALL);
    CHECK(c.floor.w==512 && c.floor.h==288 && c.texture_size==256 && c.ram_compression);
    CHECK(c.loading_screen==O2N_LOADING_DARK && c.custom_picture);
    CHECK(c.extra_memory && c.romfs_read_ahead && c.gpu_pool_premap && c.frame_gen && c.fourth_core==2 && c.fan==3);
    CHECK(c.online_events && c.clock_date==20240229);
    CHECK(!strcmp(c.cloud_host,"demo.invalid") && c.cloud_time_port==1234);
    CHECK(c.docked_output==1080 && c.diagnostics && c.draw_timing && c.gpu_timing==2);
    CHECK(c.draw_dump_sticks && c.option_count==1 && !c.option_on[0]);
    CHECK(!o2n_config_set_option(&c,"bad name",true));
    CHECK(o2n_config_set_option(&c,"detail",true) && c.option_count==1 && c.option_on[0]);
    /* The last duplicate wins, and a save keeps a line that this version does not know.
       A leftover temp file must never replace a completed save. */
    put("settings.ini.tmp","fps_limit=21\n");
    CHECK(o2n_config_save(&c,"settings.ini"));
    CHECK(o2n_config_load(&back,"settings.ini"));
    CHECK(back.custom_picture && back.fps_limit==45 && back.option_on[0] && back.cloud_time_port==1234);
    CHECK(back.clock_date==20240229 && back.log_level==2 && back.render.w==1024);
    FILE *fp=fopen("settings.ini","r");
    if (!fp) exit(2);
    char line[512];
    int unknown=0;
    while (fgets(line,sizeof line,fp)) unknown+=!strcmp(line,"unknown=stored\n");
    fclose(fp);
    CHECK(unknown==1);
    fp=fopen("long.ini","w");
    if (!fp) exit(2);
    fprintf(fp,"cloud_host=%05000d\nfps_limit=100\nversion=2\nlog_level=info\n",1);
    fclose(fp);
    CHECK(o2n_config_load(&c,"long.ini") && !*c.cloud_host && c.fps_limit==30);
    CHECK(c.log_level==1);
    CHECK(!o2n_config_save(&c,"missing/path.ini"));
    CHECK(o2n_config_reset(&c,NULL,"absent.ini") && c.log_level==O2N_LOG_OFF);
    put("cut.ini","fps_limit=40\n");
    put("cut.ini.new","fps_limit=5");
    CHECK(o2n_config_reset(&c,NULL,"cut.ini") && access("cut.ini",F_OK) && access("cut.ini.new",F_OK));
    O2nUpdateConfig update={.enabled=true,.url="https://example.invalid/test"};
    CHECK(o2n_update_save(&update,"update.ini"));
    O2nUpdateConfig restored;
    o2n_update_load(&restored,"update.ini");
    CHECK(restored.enabled && !strcmp(restored.url,update.url));
}

static bool holds(const char *path, const char *want)
{
    char text[4096];
    FILE *f=fopen(path,"r");
    if (!f) return false;
    text[fread(text,1,sizeof text-1,f)]=0;
    fclose(f);
    if (!strcmp(text,want)) return true;
    fprintf(stderr,"%s holds:\n%s",path,text);
    return false;
}

#define HEAD "# PKP2NX game settings. Written by the settings app: what is not here is at its default.\nversion = 3\n"
/* What a save writes: the player's choices only, into the lines there are. */
static void saving(void)
{
    static O2nGameInfo older, newer;
    O2nConfig c;
    put("game.ini","title_id=1\nrender=960x540\ntexture_size=512\nfourth_core=service\nonline_events=on\n");
    CHECK(o2n_profile_load(&older,"game.ini"));
    put("game.ini","title_id=1\nrender=864x486\ntexture_size=256\nfourth_core=on\ndynamic=off\n");
    CHECK(o2n_profile_load(&newer,"game.ini"));

    /* One change leaves the rest open: a later version's defaults still count. */
    remove("s.ini");
    CHECK(o2n_config_load(&c,"s.ini"));
    o2n_config_game_defaults(&c,&older);
    CHECK(!c.chosen && c.render.w==960);
    c.overlay=true;
    CHECK(o2n_config_save(&c,"s.ini") && holds("s.ini",HEAD "overlay = on\n"));
    CHECK(o2n_config_load(&c,"s.ini") && !c.chosen);
    o2n_config_game_defaults(&c,&newer);
    CHECK(c.overlay && c.render.w==864 && c.texture_size==256 && c.fourth_core==1 && !c.dynamic && !c.online_events);

    /* A choice stays one, also when it is the default, and when it goes back to it. */
    c.texture_size=512;
    c.fps_limit=30;
    c.chosen|=O2N_CHOSE_TEXTURE_SIZE|O2N_CHOSE_FPS_LIMIT;
    c.overlay=false;
    CHECK(o2n_config_set_option(&c,"detail",true));
    CHECK(o2n_config_save(&c,"s.ini"));
    CHECK(holds("s.ini",HEAD "overlay = off\ntexture_size = 512\nfps_limit = 30\noption = detail on\n"));
    CHECK(o2n_config_load(&c,"s.ini") && c.chosen==(O2N_CHOSE_TEXTURE_SIZE|O2N_CHOSE_FPS_LIMIT));
    o2n_config_game_defaults(&c,&newer);
    CHECK(c.texture_size==512 && c.render.w==864);

    /* The player's file: only what changed changes. Not known here: a key, a value and an option
       of a later version. The last line has no end. */
    put("s.ini","# mine\n\nlater = 1\nrender=1024x576\nfps_limit=25\n  overlay=on\r\nloading_screen = aurora\n"
                "log_level = loud\nfps_limit = 40\noption = later:x on\noption = detail  off\ntexture_size=128");
    CHECK(o2n_config_load(&c,"s.ini") && c.fps_limit==40 && c.option_count==2);
    c.option_count=1; /* as o2n_config_prune_options leaves out what the profile does not have */
    strcpy(c.option_name[0],"detail");
    c.option_on[0]=true;
    c.log_level=1;
    c.frame_gen=true;
    CHECK(o2n_config_save(&c,"s.ini"));
    CHECK(holds("s.ini","# mine\n\nlater = 1\nrender=1024x576\nfps_limit = 40\n  overlay=on\r\nloading_screen = aurora\n"
                "log_level = info\noption = later:x on\noption = detail on\ntexture_size=128\nframe_gen = on\n"));

    /* A file of an older version has every key: it says the same after a load and a save. */
    put("full.ini",settings);
    O2nConfig before;
    CHECK(o2n_config_load(&before,"full.ini") && o2n_config_save(&before,"full.ini"));
    CHECK(o2n_config_load(&c,"full.ini") && c.chosen==O2N_CHOSE_ALL && !memcmp(&c,&before,sizeof c));

    /* After a cut only the new file may be left (o2n/wholefile.h): a save starts from that. */
    CHECK(!rename("s.ini","s.ini.new") && o2n_config_load(&c,"s.ini") && c.frame_gen);
    c.frame_gen=false;
    CHECK(!rename("s.ini","s.ini.new") && o2n_config_save(&c,"s.ini"));
    CHECK(o2n_config_load(&c,"s.ini") && !c.frame_gen && c.fps_limit==40 && access("s.ini.new",F_OK));
    /* One that cannot be read is not written over. */
    CHECK(!mkdir("folder.ini",0777) && !o2n_config_save(&c,"folder.ini"));
}

static void profile_fields(void)
{
    O2nGameInfo *g=&game;
    CHECK(!o2n_profile_load(g,"missing.ini"));
    put("game.ini","name=No title\n");
    CHECK(!o2n_profile_load(g,"game.ini"));
    put("game.ini","title_id=0x0100000000000123\n");
    CHECK(o2n_profile_load(g,"game.ini") && g->lazy_heap_mib==9728 && g->lazy_chunk_kib==64);
    CHECK(g->lazy_alias && g->zram_pools && g->map_headroom_mib==128 && g->gs_fold==1);
    put("game.ini",profile);
    CHECK(o2n_profile_load(g,"game.ini"));
    CHECK(g->title_id==0x0100000000000123ULL && !strcmp(g->name,"Synthetic profile"));
    CHECK(!g->bad_line[O2N_BAD_OPTION] && g->option_count==3 && !strcmp(g->option[0].note,"Sample label"));
    CHECK(g->patch_count==1 && g->patch[0].option==1 && g->code.count==1);
    CHECK(g->scene_word_count==6 && g->scene_step.w==32 && g->scene_aim==85);
    CHECK(g->memory==1 && g->lazy_heap_mib==4096 && g->lazy_chunk_kib==128);
    CHECK(!g->lazy_alias && !g->zram_pools && g->map_headroom_mib==256 && g->map_quick);
    CHECK(g->zram_hot_backoff && g->shader_prefetch_mib==8 && g->reclaim_urgent_below_mib==128);
    CHECK(g->memory_wait_wake && g->handheld_clocks==1 && g->romfs_hide_count==1);
    CHECK(!strcmp(g->language,"en-US") && g->stall_dump_count==1 && g->stall_sample_s[1]==20);
    CHECK(g->nvn_discard_pool==2 && g->barrier_l2==2 && g->bind_cache==1 && g->gs_fold==2);
    CHECK(g->lock_spin==2 && g->nvn_command_ask==2 && g->nvn_command_min==2048);
    CHECK(g->present_pacing && g->swapchain_images==3 && g->clear_skip==1 && g->async_submit_off);
    CHECK(g->sync_ahead==2 && g->frame_ahead==1 && g->render_cond==1 && g->tiled_cache==1);
    CHECK(g->cached_pools==1 && g->uncached_pools==1 && g->max_aniso==4);
    CHECK(g->texture_size==512 && g->ram_compression && g->render.w==960 && g->floor.w==640);
    CHECK(!g->dynamic_off && g->dither==1 && g->timestamps==1 && g->bisect_n==2);
    CHECK(g->bisect_ms==500 && g->skip_n==1 && g->marks && g->fourth_core==2);
    CHECK(g->vibration_gain==150 && g->local_comm_id==0x123456789abcdef0ULL);
    CHECK(g->online_events && g->event_count==1 && g->event_start[0]==20260101);
    CHECK(g->readback && g->passthrough_test && g->zalias_probe && g->present_wait==1);
    CHECK(g->serialize==1 && g->zcull==1 && g->target_barrier==2 && g->l2_wait==3);
    CHECK(g->list_split_off && g->kick_split_on && g->dry_fence_off && g->replay_rare_off);
    CHECK(g->game_log_count==1 && g->probe_count==1 && g->probe_values_count==1 && g->probe_if_count==1);
    CHECK(g->present_gate.on && g->present_gate.kmax==2 && g->present_gate_keep_n==1);
    CHECK(g->frame_steps.on && g->frame_steps.reg==3 && g->frame_steps.kmax==3);
    CHECK(g->scene_gpu_time.on && g->scene_gpu_over==950 && g->scene_gpu_under_n==15);
    CHECK(g->shader_swap_count==1 && g->shader_swap[0].option==1 && g->shader_depth_off_count==1);
    CHECK(g->scene_upscale && g->scene_fxaa && g->scene_fxaa_opt==1 && g->caller_prio_own);
}

static void choices(void)
{
    O2nConfig c;
    o2n_config_defaults(&c);
    o2n_config_game_defaults(&c,&game);
    CHECK(c.render.w==960 && c.floor.w==640 && c.texture_size==512 && c.fourth_core==2);
    CHECK(!strcmp(c.upscaling,"fsr1") && c.online_events && c.ram_compression);
    CHECK(o2n_option_same_choice(&game,1,2) && !o2n_option_same_choice(&game,0,1));
    CHECK(o2n_option_same_choice(&game,0,0) && !o2n_option_value("x","") && !o2n_option_value("up:a","u"));
    CHECK(!strcmp(o2n_option_value("up:a","up"),"a"));
    O2nOptionState state=o2n_option_state(&game,&c,0);
    CHECK(state.on && !state.chosen);
    O2nSmoothing s=o2n_smoothing(&game,&c);
    CHECK(s.member==2 && !s.picture && s.scene==O2N_UP_FSR1 && s.fxaa);
    O2nSizeList sizes=o2n_sizes_offered(&game);
    CHECK(sizes.count==12 && sizes.size[11].w==416);
    CHECK(o2n_size_within(&sizes,(O2nSize){970,541})==3);
    O2nScene ch=o2n_scene(&game,&c);
    CHECK(ch.on && ch.can_change && ch.live && ch.dynamic && ch.scene.w==960 && ch.picture.w==1280);
    char err[256];
    const uint64_t live=UINT64_C(0x100000008);
    O2nPatchPlan p={.patch=plan,.room=2};
    CHECK(!o2n_patch_plan(&game,&c,&ch,live,&p,err,sizeof err) && *err);
    p.room=O2N_PATCH_USE_MAX;
    CHECK(o2n_patch_plan(&game,&c,&ch,live,&p,err,sizeof err) && p.count==7);
    CHECK(p.scene_count==6 && plan[1].new_word==1280 && plan[2].new_word==720);
    CHECK(plan[3].new_word==8 && plan[4].new_word==1 && plan[5].new_word==2);
    /* 30 fps at scene_aim 85 is 35.29 (0x420d2d2d): the word takes the high half, rounded down. */
    CHECK(plan[6].new_word==(0x52a00008u | 0x420du<<5));
    CHECK(o2n_config_set_option(&c,"quality",false));
    state=o2n_option_state(&game,&c,0);
    CHECK(!state.on && state.chosen && !o2n_smoothing(&game,&c).fxaa);
    CHECK(o2n_patch_plan(&game,&c,&ch,live,&p,err,sizeof err) && p.count==6);
    put("bad.ini","title_id=0x0100000000000123\npatch=broken\ncode=broken\n"
                  "lazy_heap_mib=1\nlazy_chunk_kib=5\nsize=old\nreclaim_own=on\n"
                  "option=foo on First\noption=foo off Second\nromfs_hide=/wrong\n");
    CHECK(o2n_profile_load(&game,"bad.ini"));
    CHECK(game.patch_bad==1 && game.bad_line[O2N_BAD_PATCH]==2 && game.bad_line[O2N_BAD_CODE]==3);
    CHECK(game.bad_line[O2N_BAD_MEMORY]==4 && game.bad_line[O2N_BAD_SIZE_KEY]==6 && game.bad_line[O2N_BAD_GONE_KEY]==7);
    put("two.ini","title_id=1\noption=a off A\noption=b on B\n"
                  "shader_swap=@a @b 0000000000000005 0000000000000006 note\n"
                  "shader_swap=@a 0000000000000007 0000000000000008\n"
                  "shader_swap=@a @none 0000000000000009 000000000000000a\n");
    static O2nGameInfo two;
    CHECK(o2n_profile_load(&two,"two.ini") && two.shader_swap_count==2 && two.bad_line[O2N_BAD_SHADER_SWAP]==6);
    CHECK(two.shader_swap[0].option==1 && two.shader_swap[0].also==2 && two.shader_swap[0].instead==6);
    CHECK(two.shader_swap[1].option==1 && !two.shader_swap[1].also);
    put("swap.ini","title_id=1\nshader_swap=0000000000000005 0000000000000005\n"
                   "present_gate_keep=0000000000000004\nframe_steps=main+0x94 0x0 x3\n");
    static O2nGameInfo swap;
    CHECK(o2n_profile_load(&swap,"swap.ini") && swap.bad_line[O2N_BAD_SHADER_SWAP]==2);
    CHECK(!swap.shader_swap_count && swap.bad_line[O2N_BAD_PRESENT_GATE_KEEP]==3);
    CHECK(game.bad_line[O2N_BAD_OPTION]==9 && game.bad_line[O2N_BAD_ROMFS_HIDE]==10);
    const O2nGoneKey *gone=o2n_config_gone(game.gone_key);
    CHECK(!strcmp(gone->name,"reclaim_own") && *gone->why);
}

static void receipt(void)
{
    O2nReceipt r;
    const char good[]="# made up\nfile = My Game.nsp\r\nsize = 5000000000\n"
        "sha256 = 00112233445566778899aabbccddeeff00112233445566778899AABBCCDDEEFF\n"
        "title_id = 0100000000abc000\nversion = PKP1.4\nlater = x\n";
    put("r.ini",good);
    CHECK(o2n_receipt_load(&r,"r.ini") && !strcmp(r.file,"My Game.nsp") && r.size==5000000000u);
    CHECK(r.sha256[1]==0x11 && r.sha256[31]==0xff && r.title_id==0x0100000000abc000u && !strcmp(r.version,"PKP1.4"));
    CHECK(!o2n_receipt_load(&r,"none.ini"));
    /* each needed line gone, or not readable */
    const char *const keys[]={"file","size","sha","title_id"};
    for (unsigned i=0;i<4;i++) {
        char bad[sizeof good];
        strcpy(bad,good);
        char *at=strstr(bad,keys[i]);
        *at='x';
        put("r.ini",bad);
        CHECK(!o2n_receipt_load(&r,"r.ini"));
        strcpy(bad,good);
        at=strchr(strstr(bad,keys[i]),'=')+1;
        *at++=i?'-':' ';
        if (!i) *at='\n';
        put("r.ini",bad);
        CHECK(!o2n_receipt_load(&r,"r.ini"));
    }
}

int main(int argc, char **argv)
{
    char root[1024];
    snprintf(root,sizeof root,"%s/config-XXXXXX",getenv("TMPDIR") ? getenv("TMPDIR") : ".");
    if (!mkdtemp(root) || chdir(root)) return 2;
    if (argc>1 && !strcmp(argv[1],"bench")) { benchmark(); return 0; }
    preferences();
    saving();
    profile_fields();
    choices();
    receipt();
    if (failures) return 1;
    puts("CONFIG_PASS");
}
