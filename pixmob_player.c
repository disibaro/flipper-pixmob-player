#include "player.h"

#include <furi.h>
#include <gui/gui.h>
#include <gui/view_dispatcher.h>
#include <gui/modules/submenu.h>
#include <dialogs/dialogs.h>
#include <storage/storage.h>
#include <toolbox/path.h>
#include <stdio.h>
#include <string.h>

#define MIDI_DIR "/ext/midi"

typedef enum {
    ViewMenu,
    ViewStatus,
} ViewId;

typedef enum {
    MenuSelect,
    MenuPlay,
    MenuWake,
    MenuOff,
} MenuItem;

#define EVENT_WORKER_DONE 100

typedef struct {
    PlayerState* state;
} StatusModel;

typedef struct {
    Gui* gui;
    ViewDispatcher* dispatcher;
    Submenu* menu;
    View* status_view;
    DialogsApp* dialogs;
    FuriString* path;
    FuriTimer* redraw_timer;
    FuriThread* worker;
    PlayerState state;
    bool muted;
} App;

typedef enum {
    JobPlay,
    JobWake,
    JobOff,
} Job;

static Job pending_job;

static void status_draw(Canvas* canvas, void* model) {
    StatusModel* m = model;
    PlayerState* s = m->state;
    canvas_clear(canvas);
    canvas_set_font(canvas, FontPrimary);
    canvas_draw_str(canvas, 2, 10, s->title);
    canvas_set_font(canvas, FontSecondary);
    canvas_draw_str(canvas, 2, 24, s->message);

    char line[40];
    if(s->note >= 0) {
        snprintf(line, sizeof(line), "Note %d", s->note);
        canvas_draw_str(canvas, 2, 36, line);
    }
    if(s->color >= 0) {
        snprintf(line, sizeof(line), "Colour: %s", player_color_name(s->color));
        canvas_draw_str(canvas, 2, 46, line);
    }
    canvas_draw_frame(canvas, 2, 50, 124, 7);
    canvas_draw_box(canvas, 3, 51, (uint8_t)(122 * s->progress / 100), 5);
    canvas_draw_str_aligned(canvas, 2, 63, AlignLeft, AlignBottom, s->mute ? "OK: unmute" : "OK: mute");
    canvas_draw_str_aligned(canvas, 126, 63, AlignRight, AlignBottom, "Back: stop");
}

static bool status_input(InputEvent* event, void* context) {
    App* app = context;
    if(event->type == InputTypeShort && event->key == InputKeyBack) {
        app->state.stop = true;
    } else if(event->type == InputTypeShort && event->key == InputKeyOk) {
        app->muted = !app->muted;
        app->state.mute = app->muted;
    }
    return true;
}

static void redraw_tick(void* context) {
    App* app = context;
    with_view_model(app->status_view, StatusModel * m, { UNUSED(m); }, true);
}

static int32_t worker_main(void* context) {
    App* app = context;
    switch(pending_job) {
    case JobPlay:
        player_play_file(furi_string_get_cstr(app->path), &app->state);
        break;
    case JobWake:
        player_wake_device(&app->state);
        break;
    case JobOff:
        player_turn_off(&app->state);
        break;
    }
    view_dispatcher_send_custom_event(app->dispatcher, EVENT_WORKER_DONE);
    return 0;
}

static void start_job(App* app, Job job, const char* title) {
    memset((void*)&app->state, 0, sizeof(PlayerState));
    snprintf(app->state.title, sizeof(app->state.title), "%s", title);
    app->state.note = -1;
    app->state.color = -1;
    app->state.mute = app->muted;
    pending_job = job;
    app->worker = furi_thread_alloc_ex("PixmobWorker", 4 * 1024, worker_main, app);
    view_dispatcher_switch_to_view(app->dispatcher, ViewStatus);
    furi_timer_start(app->redraw_timer, furi_ms_to_ticks(150));
    furi_thread_start(app->worker);
}

static void build_menu(App* app);

static void select_song(App* app) {
    Storage* storage = furi_record_open(RECORD_STORAGE);
    storage_simply_mkdir(storage, MIDI_DIR);
    furi_record_close(RECORD_STORAGE);

    DialogsFileBrowserOptions options;
    dialog_file_browser_set_basic_options(&options, ".mid", NULL);
    options.base_path = MIDI_DIR;
    FuriString* chosen = furi_string_alloc();
    FuriString* start = furi_string_alloc_set(
        furi_string_empty(app->path) ? MIDI_DIR : furi_string_get_cstr(app->path));
    if(dialog_file_browser_show(app->dialogs, chosen, start, &options)) {
        furi_string_set(app->path, chosen);
    }
    furi_string_free(start);
    furi_string_free(chosen);
    build_menu(app);
}

static void menu_callback(void* context, uint32_t index) {
    App* app = context;
    switch(index) {
    case MenuSelect:
        select_song(app);
        break;
    case MenuPlay:
        if(furi_string_empty(app->path)) {
            select_song(app);
            if(furi_string_empty(app->path)) break;
        }
        {
            FuriString* name = furi_string_alloc();
            path_extract_filename(app->path, name, true);
            start_job(app, JobPlay, furi_string_get_cstr(name));
            furi_string_free(name);
        }
        break;
    case MenuWake:
        start_job(app, JobWake, "Wake device");
        break;
    case MenuOff:
        start_job(app, JobOff, "Turn off device");
        break;
    }
}

static void build_menu(App* app) {
    submenu_reset(app->menu);
    submenu_set_header(app->menu, "Pixmob MIDI Player");
    FuriString* label = furi_string_alloc_set("Select song");
    if(!furi_string_empty(app->path)) {
        FuriString* name = furi_string_alloc();
        path_extract_filename(app->path, name, true);
        furi_string_printf(label, "Song: %s", furi_string_get_cstr(name));
        furi_string_free(name);
    }
    submenu_add_item(app->menu, furi_string_get_cstr(label), MenuSelect, menu_callback, app);
    submenu_add_item(app->menu, "Play", MenuPlay, menu_callback, app);
    submenu_add_item(app->menu, "Wake device", MenuWake, menu_callback, app);
    submenu_add_item(app->menu, "Turn off", MenuOff, menu_callback, app);
    furi_string_free(label);
}

static bool custom_event(void* context, uint32_t event) {
    App* app = context;
    if(event == EVENT_WORKER_DONE) {
        furi_timer_stop(app->redraw_timer);
        furi_thread_join(app->worker);
        furi_thread_free(app->worker);
        app->worker = NULL;
        view_dispatcher_switch_to_view(app->dispatcher, ViewMenu);
        return true;
    }
    return false;
}

static bool navigation_event(void* context) {
    // Back in the status view is handled by the view itself; Back in the menu exits.
    App* app = context;
    return app->worker != NULL;
}

int32_t pixmob_player_app(void* p) {
    UNUSED(p);
    App* app = malloc(sizeof(App));
    memset(app, 0, sizeof(App));

    app->path = furi_string_alloc();
    app->dialogs = furi_record_open(RECORD_DIALOGS);
    app->gui = furi_record_open(RECORD_GUI);
    app->dispatcher = view_dispatcher_alloc();
    view_dispatcher_attach_to_gui(app->dispatcher, app->gui, ViewDispatcherTypeFullscreen);
    view_dispatcher_set_event_callback_context(app->dispatcher, app);
    view_dispatcher_set_custom_event_callback(app->dispatcher, custom_event);
    view_dispatcher_set_navigation_event_callback(app->dispatcher, navigation_event);

    app->menu = submenu_alloc();
    build_menu(app);
    view_dispatcher_add_view(app->dispatcher, ViewMenu, submenu_get_view(app->menu));

    app->status_view = view_alloc();
    view_allocate_model(app->status_view, ViewModelTypeLocking, sizeof(StatusModel));
    with_view_model(app->status_view, StatusModel * m, { m->state = &app->state; }, false);
    view_set_context(app->status_view, app);
    view_set_draw_callback(app->status_view, status_draw);
    view_set_input_callback(app->status_view, status_input);
    view_dispatcher_add_view(app->dispatcher, ViewStatus, app->status_view);

    app->redraw_timer = furi_timer_alloc(redraw_tick, FuriTimerTypePeriodic, app);

    view_dispatcher_switch_to_view(app->dispatcher, ViewMenu);
    view_dispatcher_run(app->dispatcher);

    if(app->worker) {
        app->state.stop = true;
        furi_thread_join(app->worker);
        furi_thread_free(app->worker);
    }
    furi_timer_free(app->redraw_timer);
    view_dispatcher_remove_view(app->dispatcher, ViewStatus);
    view_dispatcher_remove_view(app->dispatcher, ViewMenu);
    view_free(app->status_view);
    submenu_free(app->menu);
    view_dispatcher_free(app->dispatcher);
    furi_record_close(RECORD_GUI);
    furi_record_close(RECORD_DIALOGS);
    furi_string_free(app->path);
    free(app);
    return 0;
}
