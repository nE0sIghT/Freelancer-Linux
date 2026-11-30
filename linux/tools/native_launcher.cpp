// Native desktop launcher. Runs before the game and shares no engine state.
#include <gtk/gtk.h>
#include <SDL3/SDL.h>
#include "display_modes.h"
#include "ui_improvements.h"
#include "render_distance_options.h"
#include <unistd.h>
#include <signal.h>
#include <algorithm>
#include <memory>
#include <array>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>
#include <utility>

namespace {
struct Launcher {
    GtkWidget *window{}, *data{}, *language{}, *fullscreen{}, *resolution{}, *multisample{}, *anisotropy{}, *logging{}, *postprocessing{}, *vsync{}, *frameLimit{}, *status{};
    GtkWidget* walkMode{};
    GtkWidget* gamepad{};
    GtkWidget* mouseWheelScroll{};
    GKeyFile* config = g_key_file_new();
    GSubprocess* installer = nullptr;
    GtkWidget *progress{}, *playButton{}, *installButton{}, *packsButton{};
    guint pulse = 0, cancelTimeout = 0;
    std::vector<std::vector<std::string>> jobs;
    std::size_t jobIndex = 0;
    std::string jobCaption;
    bool cancelled = false, launchAfterJob = false;
    bool jobExited = false, jobSuccessful = false, downloadProgress = false;
    unsigned openStreams = 0;
    std::string jobError, diagnostic;
    std::string configPath, executable;
    std::vector<std::string> arguments;
    bool explicitData = false, explicitLanguage = false, play = false;
    std::string get(const char* key, const char* fallback) {
        gchar* value = g_key_file_get_string(config, "Launcher", key, nullptr);
        std::string result = value ? value : fallback;
        g_free(value);
        return result;
    }
    void set(const char* key, const std::string& value) {
        g_key_file_set_string(config, "Launcher", key, value.c_str());
    }
};
// GTK's symbolic control icons use SVG. Load the bundled cache as GdkPixbuf's
// default before SDL or GTK can initialize it from the host.
bool initialize_pixbuf(const std::filesystem::path& executable) {
    const auto loader = executable.parent_path() / "libpixbufloader-svg.so";
    if (!std::filesystem::is_regular_file(loader)) return true;
    gchar* directory = g_dir_make_tmp("freelancer-pixbuf-XXXXXX", nullptr);
    if (!directory) return false;
    const auto cache = std::filesystem::path(directory) / "loaders.cache";
    gchar* escaped = g_strescape(loader.c_str(), nullptr);
    const std::string text = std::string("\"") + escaped + "\"\n"
        "\"svg\" 6 \"gdk-pixbuf\" \"Scalable Vector Graphics\" \"LGPL\"\n"
        "\"image/svg+xml\" \"image/svg\" \"image/svg-xml\" \"\"\n"
        "\"svg\" \"svgz\" \"svg.gz\" \"\"\n"
        "\" <svg\" \"*    \" 100\n\" <!DOCTYPE svg\" \"*             \" 100\n\n";
    const bool ready = g_file_set_contents(cache.c_str(), text.c_str(), text.size(), nullptr);
    if (ready) {
        gchar* previous = g_strdup(g_getenv("GDK_PIXBUF_MODULE_FILE"));
        g_setenv("GDK_PIXBUF_MODULE_FILE", cache.c_str(), TRUE);
        g_slist_free(gdk_pixbuf_get_formats());
        if (previous)
            g_setenv("GDK_PIXBUF_MODULE_FILE", previous, TRUE);
        else
            g_unsetenv("GDK_PIXBUF_MODULE_FILE");
        g_free(previous);
    }
    unlink(cache.c_str());
    rmdir(directory);
    g_free(escaped);
    g_free(directory);
    return ready;
}
std::string saved_anisotropy(Launcher& app) {
    GKeyFile* profile = g_key_file_new();
    const auto path = std::filesystem::path(app.configPath).parent_path() / "PerfOptions.ini";
    std::string result = app.get("anisotropy", "0");
    if (g_key_file_load_from_file(profile, path.c_str(), G_KEY_FILE_NONE, nullptr)) {
        GError* error = nullptr;
        const double fraction = g_key_file_get_double(profile, "PerfOptions", "texture_max_anisotropy", &error);
        if (!error && std::isfinite(fraction) && fraction >= 0 && fraction <= 1) {
            const int level = static_cast<int>(fraction * 16 + .5);
            result = std::to_string(level > 1 ? level : 0);
        }
        g_clear_error(&error);
    }
    g_key_file_free(profile);
    return result;
}
// Fullscreen geometries offered by the primary display. Runs before any GTK
// display is opened: SDL queries and releases the video subsystem here so the
// two libraries never share display-handling state (locale/decoration paths).
std::vector<display_modes::Mode> primaryFullscreenModes() {
    std::vector<display_modes::Mode> result;
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        SDL_Quit();
        return result;
    }
    SDL_DisplayID primaryValue = SDL_GetPrimaryDisplay();
    SDL_DisplayID* displays = nullptr;
    int displayCount = 0;
    bool displaysOwned = false;
    if (primaryValue) {
        displays = &primaryValue;
        displayCount = 1;
    } else {
        displays = SDL_GetDisplays(&displayCount);
        displaysOwned = true;
    }
    if (displays) {
        for (int i = 0; i < displayCount; ++i) {
            int count = 0;
            SDL_DisplayMode** modes = SDL_GetFullscreenDisplayModes(displays[i], &count);
            for (int m = 0; m < count && modes; ++m)
                result.push_back({modes[m]->w, modes[m]->h});
            SDL_free(modes);
        }
        if (displaysOwned)
            SDL_free(displays);
    }
    SDL_Quit();
    return result;
}
GtkWidget* row(GtkWidget* box, const char* title, GtkWidget* control) {
    auto* line = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    auto* label = gtk_label_new(title);
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    gtk_widget_set_size_request(label, 160, -1);
    gtk_box_pack_start(GTK_BOX(line), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(line), control, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(box), line, FALSE, FALSE, 0);
    return control;
}
gboolean pulse_progress(gpointer opaque) {
    auto& app = *static_cast<Launcher*>(opaque);
    if (!app.downloadProgress) gtk_progress_bar_pulse(GTK_PROGRESS_BAR(app.progress));
    return G_SOURCE_CONTINUE;
}
void run_job(Launcher& app);
void start(GtkButton*, gpointer);
void finish_job(Launcher& app) {
    if (!app.jobExited || app.openStreams) return;
    const bool ok = app.jobSuccessful && app.jobError.empty();
    g_clear_object(&app.installer);
    if (ok && !app.cancelled && ++app.jobIndex < app.jobs.size()) {
        run_job(app);
        return;
    }
    if (app.pulse) g_source_remove(app.pulse);
    app.pulse = 0;
    if (app.cancelTimeout) g_source_remove(app.cancelTimeout);
    app.cancelTimeout = 0;
    gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(app.progress), ok ? 1.0 : 0.0);
    gtk_progress_bar_set_show_text(GTK_PROGRESS_BAR(app.progress), FALSE);
    const bool resumePlay = ok && !app.cancelled && app.launchAfterJob;
    app.launchAfterJob = false;
    const char* message = app.cancelled ? "Installation cancelled." : ok ? app.jobCaption.c_str() :
        !app.jobError.empty() ? app.jobError.c_str() : !app.diagnostic.empty() ?
        app.diagnostic.c_str() : "Installation failed.";
    gtk_label_set_text(GTK_LABEL(app.status), message);
    gtk_widget_set_sensitive(app.playButton, TRUE);
    gtk_widget_set_sensitive(app.installButton, TRUE);
    if (app.packsButton) gtk_widget_set_sensitive(app.packsButton, TRUE);
    if (resumePlay) start(nullptr, &app);
}
struct InstallerOutput {
    Launcher* app;
    GDataInputStream* stream;
    bool diagnostic;
};
void read_installer_line(GObject* object, GAsyncResult* result, gpointer opaque) {
    auto* input = static_cast<InstallerOutput*>(opaque);
    auto& app = *input->app;
    gsize length = 0;
    GError* error = nullptr;
    gchar* line = g_data_input_stream_read_line_finish(G_DATA_INPUT_STREAM(object), result, &length, &error);
    if (!line) {
        if (error && app.jobError.empty()) app.jobError = error->message;
        g_clear_error(&error);
        g_input_stream_close(G_INPUT_STREAM(input->stream), nullptr, nullptr);
        g_object_unref(input->stream);
        delete input;
        --app.openStreams;
        finish_job(app);
        return;
    }
    if (input->diagnostic) {
        gchar* valid = g_utf8_make_valid(line, length);
        app.diagnostic += valid;
        app.diagnostic += '\n';
        if (app.diagnostic.size() > 8192) {
            std::size_t cut = app.diagnostic.size() - 8192;
            while (cut < app.diagnostic.size() && (static_cast<unsigned char>(app.diagnostic[cut]) & 0xc0) == 0x80) ++cut;
            app.diagnostic.erase(0, cut);
        }
        g_free(valid);
    } else {
        unsigned long long done = 0, total = 0;
        if (!app.cancelled && std::sscanf(line, "PROGRESS %llu %llu", &done, &total) == 2 && total && done <= total) {
            app.downloadProgress = true;
            gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(app.progress), double(done) / double(total));
            gchar* current = g_format_size(done);
            gchar* target = g_format_size(total);
            const std::string text = "Download " + std::string(current) + " / " + target;
            gtk_progress_bar_set_text(GTK_PROGRESS_BAR(app.progress), text.c_str());
            gtk_progress_bar_set_show_text(GTK_PROGRESS_BAR(app.progress), TRUE);
            g_free(current); g_free(target);
        }
    }
    g_free(line);
    g_data_input_stream_read_line_async(input->stream, G_PRIORITY_DEFAULT, nullptr, read_installer_line, input);
}
void installer_exited(GObject* object, GAsyncResult* result, gpointer opaque) {
    auto& app = *static_cast<Launcher*>(opaque);
    GError* error = nullptr;
    const bool waited = g_subprocess_wait_finish(G_SUBPROCESS(object), result, &error);
    app.jobExited = true;
    app.jobSuccessful = waited && g_subprocess_get_successful(G_SUBPROCESS(object));
    if (error) app.jobError = error->message;
    g_clear_error(&error);
    finish_job(app);
}
void installer_group(gpointer) { setpgid(0, 0); }
void run_job(Launcher& app) {
    auto* launcher = g_subprocess_launcher_new(static_cast<GSubprocessFlags>(
        G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_PIPE));
    g_subprocess_launcher_set_child_setup(launcher, installer_group, nullptr, nullptr);
    std::vector<const gchar*> args;
    for (const auto& argument : app.jobs[app.jobIndex]) args.push_back(argument.c_str());
    args.push_back(nullptr);
    GError* error = nullptr;
    app.installer = g_subprocess_launcher_spawnv(launcher, args.data(), &error);
    g_object_unref(launcher);
    if (!app.installer) {
        gtk_label_set_text(GTK_LABEL(app.status), error->message);
        g_clear_error(&error);
        if (app.pulse) g_source_remove(app.pulse);
        app.pulse = 0;
        gtk_widget_set_sensitive(app.playButton, TRUE);
        gtk_widget_set_sensitive(app.installButton, TRUE);
        if (app.packsButton) gtk_widget_set_sensitive(app.packsButton, TRUE);
        return;
    }
    app.jobExited = false;
    app.jobSuccessful = false;
    app.downloadProgress = false;
    app.openStreams = 2;
    app.jobError.clear();
    app.diagnostic.clear();
    gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(app.progress), 0.0);
    gtk_progress_bar_set_show_text(GTK_PROGRESS_BAR(app.progress), FALSE);
    const std::string status = "Applying component " + std::to_string(app.jobIndex + 1) +
        " of " + std::to_string(app.jobs.size()) + "… Cancel stops the current operation.";
    gtk_label_set_text(GTK_LABEL(app.status), status.c_str());
    if (!app.pulse) app.pulse = g_timeout_add(100, pulse_progress, &app);
    for (bool diagnostic : {false, true}) {
        GInputStream* pipe = diagnostic ? g_subprocess_get_stderr_pipe(app.installer) :
                                         g_subprocess_get_stdout_pipe(app.installer);
        auto* input = new InstallerOutput{&app, g_data_input_stream_new(pipe), diagnostic};
        g_data_input_stream_read_line_async(input->stream, G_PRIORITY_DEFAULT, nullptr, read_installer_line, input);
    }
    g_subprocess_wait_async(app.installer, nullptr, installer_exited, &app);
}
void run_jobs(Launcher& app, std::vector<std::vector<std::string>> jobs,
              const char* complete) {
    app.jobs = std::move(jobs);
    app.jobIndex = 0;
    app.cancelled = false;
    app.launchAfterJob = false;
    app.jobCaption = complete;
    gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(app.progress), 0.0);
    gtk_widget_set_sensitive(app.playButton, FALSE);
    gtk_widget_set_sensitive(app.installButton, FALSE);
    if (app.packsButton) gtk_widget_set_sensitive(app.packsButton, FALSE);
    run_job(app);
}

gboolean force_cancel(gpointer opaque) {
    auto& app = *static_cast<Launcher*>(opaque);
    app.cancelTimeout = 0;
    if (app.installer && app.cancelled) {
        const char* id = g_subprocess_get_identifier(app.installer);
        if (id) kill(-static_cast<pid_t>(std::strtol(id, nullptr, 10)), SIGKILL);
    }
    return G_SOURCE_REMOVE;
}
void cancel(GtkButton*, gpointer opaque) {
    auto& app = *static_cast<Launcher*>(opaque);
    if (!app.installer) { gtk_widget_destroy(app.window); return; }
    if (app.cancelled) return;
    app.cancelled = true;
    const char* id = g_subprocess_get_identifier(app.installer);
    if (id) kill(-static_cast<pid_t>(std::strtol(id, nullptr, 10)), SIGTERM);
    gtk_label_set_text(GTK_LABEL(app.status), "Cancelling installation…");
    app.cancelTimeout = g_timeout_add_seconds(5, force_cancel, &app);
}
gboolean closing(GtkWidget*, GdkEvent*, gpointer opaque) {
    auto& app = *static_cast<Launcher*>(opaque);
    if (!app.installer) return FALSE;
    cancel(nullptr, opaque);
    return TRUE;
}
void install(GtkButton*, gpointer opaque) {
    auto& app = *static_cast<Launcher*>(opaque);
    auto* dialog = gtk_file_chooser_dialog_new("Install from Freelancer ISO", GTK_WINDOW(app.window),
        GTK_FILE_CHOOSER_ACTION_OPEN, "Cancel", GTK_RESPONSE_CANCEL,
        "Install", GTK_RESPONSE_ACCEPT, nullptr);
    auto* movies = gtk_check_button_new_with_label("Download HD movies (preserve Russian intro audio)");
    gtk_file_chooser_set_extra_widget(GTK_FILE_CHOOSER(dialog), movies);
    gtk_widget_show(movies);
    if (gtk_dialog_run(GTK_DIALOG(dialog)) != GTK_RESPONSE_ACCEPT) {
        gtk_widget_destroy(dialog); return;
    }
    gchar* source = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dialog));
    const bool hd = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(movies));
    const auto payload = std::filesystem::path(app.executable).parent_path().parent_path();
    const std::string script = (payload / "tools/install_game_data.py").string();
    const std::string importer = (payload / "bin/import-game-resources").string();
    const std::string destination = std::filesystem::path(gtk_entry_get_text(GTK_ENTRY(app.data))).parent_path().string();
    std::vector<std::string> args{"python3", script, source ? source : "", "--importer", importer,
                                   "--destination", destination};
    if (hd) args.push_back("--hd-movies");
    g_free(source);
    gtk_widget_destroy(dialog);
    run_jobs(app, {std::move(args)}, "Game data installed. You can now play.");
}
void open_project_finished(GObject* source, GAsyncResult* result, gpointer data) {
    auto* status = GTK_LABEL(data);
    GError* error = nullptr;
    if (!g_subprocess_wait_check_finish(G_SUBPROCESS(source), result, &error)) {
        const std::string message = std::string("Could not open the browser. ") + error->message;
        gtk_label_set_text(status, message.c_str());
        g_clear_error(&error);
    }
    g_object_unref(status);
}
gboolean open_project_link(GtkLinkButton* button, gpointer data) {
    auto* status = GTK_LABEL(data);
    gtk_label_set_text(status, "");
    auto* launcher = g_subprocess_launcher_new(G_SUBPROCESS_FLAGS_NONE);
    if (g_getenv("FREELANCER_APPIMAGE_ENV")) {
        const char* const keys[] = {"LD_LIBRARY_PATH", "GTK_PATH", "GIO_EXTRA_MODULES",
            "LIBDECOR_PLUGIN_DIR", "FONTCONFIG_PATH", "FONTCONFIG_FILE", "XLOCALEDIR",
            "DXVK_WSI_DRIVER"};
        for (const char* key : keys) {
            const std::string saved = std::string("FREELANCER_HOST_") + key;
            const char* value = g_getenv(saved.c_str());
            if (value && *value)
                g_subprocess_launcher_setenv(launcher, key, value, TRUE);
            else
                g_subprocess_launcher_unsetenv(launcher, key);
            g_subprocess_launcher_unsetenv(launcher, saved.c_str());
        }
        g_subprocess_launcher_unsetenv(launcher, "FREELANCER_APPIMAGE_ENV");
    }

    const char* uri = gtk_link_button_get_uri(button);
    gchar* opener = g_find_program_in_path("xdg-open");
    const char* const desktop[] = {opener, uri, nullptr};
    const char* const gio[] = {"gio", "open", uri, nullptr};
    GError* error = nullptr;
    auto* process = g_subprocess_launcher_spawnv(launcher, opener ? desktop : gio, &error);
    g_free(opener);
    g_object_unref(launcher);
    if (process) {
        g_subprocess_wait_check_async(process, nullptr, open_project_finished, g_object_ref(status));
        g_object_unref(process);
    } else {
        const std::string message = std::string("Could not open the browser. ") + error->message;
        gtk_label_set_text(status, message.c_str());
        g_clear_error(&error);
    }
    return TRUE;
}
void add_project_link(GtkWidget* panel, const char* url, const char* name, const char* author) {
    auto* credits = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    auto* project = gtk_link_button_new_with_label(url, name);
    gtk_box_pack_start(GTK_BOX(credits), project, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(credits), gtk_label_new(author), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(panel), credits, FALSE, FALSE, 0);

    auto* status = gtk_label_new(nullptr);
    gtk_label_set_line_wrap(GTK_LABEL(status), TRUE);
    gtk_label_set_xalign(GTK_LABEL(status), 0);
    gtk_box_pack_start(GTK_BOX(panel), status, FALSE, FALSE, 0);
    g_signal_connect_object(project, "activate-link", G_CALLBACK(open_project_link), status,
                            G_CONNECT_DEFAULT);
}
std::filesystem::path hd_game_path(const std::filesystem::path& data) {
    auto path = data.lexically_normal();
    if (!path.has_filename()) path = path.parent_path();
    auto game = path.parent_path();
    if (game.parent_path().filename() == "languages") game = game.parent_path().parent_path();
    return game.empty() ? "." : game;
}
bool hd_recovery_needed(const std::filesystem::path& game) {
    const auto state = game / ".freelancer-hd";
    std::error_code error;
    for (const auto& item : std::filesystem::directory_iterator(state, error)) {
        const auto name = item.path().filename().string();
        if (name.rfind(".pending-", 0) == 0 || name.rfind(".disabling-", 0) == 0)
            return true;
    }
    // Early graphics installs replaced the atlas without its matching layout.
    const auto receipt = state / "hd-edition-graphics/receipt.json";
    gchar* contents = nullptr;
    gsize length = 0;
    if (!g_file_get_contents(receipt.c_str(), &contents, &length, nullptr))
        return false;
    gchar* lower = g_ascii_strdown(contents, length);
    const bool missingLayout = std::strstr(lower, "/mouse.ini\"") == nullptr;
    g_free(lower);
    g_free(contents);
    return missingLayout;
}
std::string hd_installer(const Launcher& app) {
    return (std::filesystem::path(app.executable).parent_path().parent_path() /
            "tools/install_hd_pack.py").string();
}
struct HdCacheAction {
    GtkWidget* dialog;
    GtkWidget* list;
    GtkWidget* status;
    GtkWidget* row;
    GtkWidget* toggle;
    GtkWidget* remove;
    bool earlierPack;
    std::string label;
    std::string installer;
    std::string game;
    std::string id;
};
void hd_cache_finished(GObject* process, GAsyncResult* result, gpointer opaque) {
    std::unique_ptr<HdCacheAction> action(static_cast<HdCacheAction*>(opaque));
    GError* error = nullptr;
    gchar* diagnostic = nullptr;
    auto* job = G_SUBPROCESS(process);
    const bool communicated = g_subprocess_communicate_utf8_finish(job, result, nullptr, &diagnostic, &error);
    const bool removed = communicated && g_subprocess_get_successful(job);
    if (gtk_widget_get_visible(action->dialog)) {
        g_object_set_data(G_OBJECT(action->dialog), "deleting-hd-cache", nullptr);
        gtk_dialog_set_response_sensitive(GTK_DIALOG(action->dialog), GTK_RESPONSE_ACCEPT, TRUE);
        gtk_dialog_set_response_sensitive(GTK_DIALOG(action->dialog), GTK_RESPONSE_CANCEL, TRUE);
        gtk_widget_set_sensitive(action->list, TRUE);
        const char* message = removed ? "Cached files deleted." :
            error ? error->message : diagnostic && *diagnostic ? diagnostic : "Could not delete cached files.";
        gtk_label_set_text(GTK_LABEL(action->status), message);
        if (removed) {
            if (action->earlierPack) {
                auto* packList = gtk_widget_get_parent(action->row);
                gtk_widget_hide(action->row);
                GList* rows = gtk_container_get_children(GTK_CONTAINER(packList));
                bool remaining = false;
                for (GList* row = rows; row; row = row->next)
                    remaining |= gtk_widget_get_visible(GTK_WIDGET(row->data));
                g_list_free(rows);
                if (!remaining) gtk_widget_hide(gtk_widget_get_parent(packList));
            } else {
                gtk_button_set_label(GTK_BUTTON(action->toggle), action->label.c_str());
                gtk_widget_hide(action->remove);
            }
        }
    }
    g_clear_error(&error);
    g_free(diagnostic);
    g_object_unref(action->dialog);
}
void delete_hd_cache(GtkButton*, gpointer opaque) {
    const auto& action = *static_cast<HdCacheAction*>(opaque);
    const gchar* args[] = {"python3", action.installer.c_str(), "--game", action.game.c_str(),
                           "--delete-cache", action.id.c_str(), nullptr};
    GError* error = nullptr;
    auto* job = g_subprocess_newv(args, static_cast<GSubprocessFlags>(
        G_SUBPROCESS_FLAGS_STDOUT_SILENCE | G_SUBPROCESS_FLAGS_STDERR_PIPE), &error);
    if (!job) {
        gtk_label_set_text(GTK_LABEL(action.status), error->message);
        gtk_widget_show(action.status);
        g_clear_error(&error);
        return;
    }
    gtk_label_set_text(GTK_LABEL(action.status), "Deleting cached files…");
    gtk_widget_show(action.status);
    gtk_dialog_set_response_sensitive(GTK_DIALOG(action.dialog), GTK_RESPONSE_ACCEPT, FALSE);
    gtk_dialog_set_response_sensitive(GTK_DIALOG(action.dialog), GTK_RESPONSE_CANCEL, FALSE);
    gtk_widget_set_sensitive(action.list, FALSE);
    g_object_set_data(G_OBJECT(action.dialog), "deleting-hd-cache", GINT_TO_POINTER(1));
    g_object_ref(action.dialog);
    g_subprocess_communicate_utf8_async(job, nullptr, nullptr, hd_cache_finished, new HdCacheAction(action));
    g_object_unref(job);
}
void select_packs(GtkButton*, gpointer opaque) {
    auto& app = *static_cast<Launcher*>(opaque);
    const auto payload = std::filesystem::path(app.executable).parent_path().parent_path();
    GKeyFile* index = g_key_file_new();
    GError* error = nullptr;
    if (!g_key_file_load_from_file(index, (payload / "tools/hd_packs.ini").c_str(),
                                  G_KEY_FILE_NONE, &error)) {
        gtk_label_set_text(GTK_LABEL(app.status), error->message);
        g_clear_error(&error); g_key_file_free(index); return;
    }
    const auto game = hd_game_path(gtk_entry_get_text(GTK_ENTRY(app.data)));
    const auto installer = hd_installer(app);
    auto* dialog = gtk_dialog_new_with_buttons("HD components", GTK_WINDOW(app.window),
        GTK_DIALOG_MODAL, "Cancel", GTK_RESPONSE_CANCEL, "Apply", GTK_RESPONSE_ACCEPT, nullptr);
    gtk_window_set_default_size(GTK_WINDOW(dialog), 560, -1);
    gtk_dialog_set_default_response(GTK_DIALOG(dialog), GTK_RESPONSE_ACCEPT);
    g_signal_connect(dialog, "delete-event", G_CALLBACK(+[](GtkWidget* widget, GdkEvent*, gpointer) -> gboolean {
        return g_object_get_data(G_OBJECT(widget), "deleting-hd-cache") != nullptr;
    }), nullptr);
    auto* content = gtk_dialog_get_content_area(GTK_DIALOG(dialog));
    gtk_container_set_border_width(GTK_CONTAINER(content), 16);
    add_project_link(content, "https://github.com/FLHDE/freelancer-hd-edition",
                     "Freelancer: HD Edition", "by the HD Edition team");
    auto* description = gtk_label_new(
        "Check a component to enable it. Unchecking restores the original files and keeps the download.");
    gtk_label_set_line_wrap(GTK_LABEL(description), TRUE);
    gtk_box_pack_start(GTK_BOX(content), description, FALSE, FALSE, 8);
    auto* list = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_box_pack_start(GTK_BOX(content), list, FALSE, FALSE, 0);
    auto* status = gtk_label_new(nullptr);
    gtk_label_set_line_wrap(GTK_LABEL(status), TRUE);
    gtk_label_set_xalign(GTK_LABEL(status), 0.0f);
    gtk_widget_set_no_show_all(status, TRUE);
    gtk_box_pack_start(GTK_BOX(content), status, FALSE, FALSE, 8);

    constexpr const char* graphicsId = "hd-edition-graphics";
    gsize replacedCount = 0;
    gchar** replaced = g_key_file_get_string_list(index, graphicsId, "supersedes", &replacedCount, nullptr);
    std::vector<std::string> earlierIds;
    for (gsize i = 0; i < replacedCount; ++i)
        earlierIds.emplace_back(replaced[i]);
    g_strfreev(replaced);
    auto* earlier = gtk_expander_new("Earlier texture packs");
    auto* earlierList = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_container_add(GTK_CONTAINER(earlier), earlierList);
    GtkWidget* graphics = nullptr;
    struct Choice {
        std::string id;
        GtkWidget* toggle;
        bool enabled;
        bool earlierPack;
    };
    const auto state = game / ".freelancer-hd";
    std::vector<Choice> choices;
    gsize count = 0;
    gchar** groups = g_key_file_get_groups(index, &count);
    for (gsize n = 0; n < count; ++n) {
        const std::string id = groups[n];
        const bool earlierPack = std::find(earlierIds.begin(), earlierIds.end(), id) != earlierIds.end();
        const bool disabling = std::filesystem::is_directory(state / (".disabling-" + id));
        const bool enabled = !disabling && std::filesystem::is_regular_file(state / id / "receipt.json");
        const bool cached = !enabled && (disabling || std::filesystem::is_directory(state / (".cached-" + id)));
        if (earlierPack && !enabled && !cached) continue;
        gchar* title = g_key_file_get_string(index, groups[n], "title", nullptr);
        if (!title) continue;
        const guint64 bytes = g_key_file_get_uint64(index, groups[n], "total_bytes", nullptr);
        gchar* size = g_format_size(bytes);
        const std::string label = std::string(title) + " — " + size;
        const std::string activeLabel = label + (cached ? " (cached)" : "");
        auto* toggle = gtk_check_button_new_with_label(activeLabel.c_str());
        gchar* details = g_key_file_get_string(index, groups[n], "description", nullptr);
        if (details) gtk_widget_set_tooltip_text(toggle, details);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(toggle), enabled);
        auto* option = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        gtk_box_pack_start(GTK_BOX(option), toggle, TRUE, TRUE, 0);
        if (cached) {
            auto* remove = gtk_button_new_with_label("Delete cached files");
            auto* action = new HdCacheAction{dialog, list, status, option, toggle, remove, earlierPack,
                                             label, installer, game.string(), id};
            g_object_set_data_full(G_OBJECT(remove), "hd-cache-action", action,
                                   +[](gpointer data) { delete static_cast<HdCacheAction*>(data); });
            g_signal_connect(remove, "clicked", G_CALLBACK(delete_hd_cache), action);
            g_signal_connect_object(toggle, "toggled", G_CALLBACK(+[](GtkToggleButton* selected, GtkWidget* button) {
                gtk_widget_set_sensitive(button, !gtk_toggle_button_get_active(selected));
            }), remove, G_CONNECT_DEFAULT);
            gtk_box_pack_start(GTK_BOX(option), remove, FALSE, FALSE, 0);
        }
        gtk_box_pack_start(GTK_BOX(earlierPack ? earlierList : list), option, FALSE, FALSE, 0);
        if (id == graphicsId) graphics = toggle;
        choices.push_back({id, toggle, enabled, earlierPack});
        g_free(title); g_free(size); g_free(details);
    }
    const auto updateEarlier = +[](GtkToggleButton* toggle, gpointer opaque) {
        const auto& options = *static_cast<const std::vector<Choice>*>(opaque);
        const bool fullGraphics = gtk_toggle_button_get_active(toggle);
        for (const auto& option : options) {
            if (option.earlierPack)
                gtk_widget_set_sensitive(option.toggle, !fullGraphics);
        }
    };
    if (std::any_of(choices.begin(), choices.end(), [](const Choice& choice) { return choice.earlierPack; })) {
        gtk_box_pack_start(GTK_BOX(list), earlier, FALSE, FALSE, 0);
        if (graphics) {
            g_signal_connect(graphics, "toggled", G_CALLBACK(updateEarlier), &choices);
            updateEarlier(GTK_TOGGLE_BUTTON(graphics), &choices);
        }
    } else {
        g_object_ref_sink(earlier);
        gtk_widget_destroy(earlier);
        g_object_unref(earlier);
    }
    gtk_widget_show_all(dialog);
    const int response = gtk_dialog_run(GTK_DIALOG(dialog));
    if (response == GTK_RESPONSE_ACCEPT) {
        std::vector<std::vector<std::string>> jobs;
        const bool fullGraphics = graphics && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(graphics));
        for (bool enabling : {false, true}) {
            for (const auto& choice : choices) {
                const bool selected = !(fullGraphics && choice.earlierPack) &&
                    gtk_widget_get_visible(gtk_widget_get_parent(choice.toggle)) &&
                    gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(choice.toggle));
                if (selected == enabling && selected != choice.enabled)
                    jobs.push_back({"python3", installer, "--game", game.string(),
                        enabling ? "--install" : "--disable", choice.id});
            }
        }
        if (!jobs.empty()) run_jobs(app, std::move(jobs), "Selected HD components applied.");
    }
    gtk_widget_destroy(dialog);
    g_strfreev(groups);
    g_key_file_free(index);
}
void select_flsharp(GtkButton*, gpointer opaque) {
    auto& app = *static_cast<Launcher*>(opaque);
    auto* dialog = gtk_dialog_new_with_buttons("FLSharp", GTK_WINDOW(app.window),
        GTK_DIALOG_MODAL, "Cancel", GTK_RESPONSE_CANCEL, "Apply", GTK_RESPONSE_ACCEPT, nullptr);
    auto* panel = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_container_set_border_width(GTK_CONTAINER(panel), 12);
    gtk_container_add(GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(dialog))), panel);

    add_project_link(panel, "https://github.com/BC46/FLSharp", "FLSharp", "by BC46 (MIT)");

    GtkWidget* toggles[ui_improvements::Count];
    for (int i = 0; i < ui_improvements::Count; ++i) {
        const auto& option = ui_improvements::options[i];
        const char* overrideValue = std::getenv(option.environment);
        auto* toggle = gtk_check_button_new_with_label(option.label);
        const bool enabled = overrideValue ? ui_improvements::is_on(overrideValue)
                                           : app.get(option.key, "0") == "1";
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(toggle), enabled);
        gtk_widget_set_sensitive(toggle, overrideValue == nullptr);
        if (overrideValue) gtk_widget_set_tooltip_text(toggle, option.environment);
        gtk_box_pack_start(GTK_BOX(panel), toggle, FALSE, FALSE, 0);
        toggles[i] = toggle;
    }
    gtk_widget_show_all(dialog);
    if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT) {
        for (int i = 0; i < ui_improvements::Count; ++i) {
            if (gtk_widget_get_sensitive(toggles[i]))
                app.set(ui_improvements::options[i].key,
                    gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(toggles[i])) ? "1" : "0");
        }
    }
    gtk_widget_destroy(dialog);
}
void select_draw_distance(GtkButton*, gpointer opaque) {
    auto& app = *static_cast<Launcher*>(opaque);
    auto* dialog = gtk_dialog_new_with_buttons("Draw distance", GTK_WINDOW(app.window),
        GTK_DIALOG_MODAL, "Cancel", GTK_RESPONSE_CANCEL, "Apply", GTK_RESPONSE_ACCEPT, nullptr);
    auto* panel = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_container_set_border_width(GTK_CONTAINER(panel), 12);
    gtk_container_add(GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(dialog))), panel);
    add_project_link(panel, "https://github.com/TheStarport/flplusplus", "flplusplus",
                     "by Callum McGing and contributors");

    GtkWidget* selectors[render_distance_options::SettingCount];
    for (int i = 0; i < render_distance_options::SettingCount; ++i) {
        const auto& option = render_distance_options::options[i];
        const char* overrideValue = std::getenv(option.environment);
        const auto saved = app.get(option.key, "100");
        auto* combo = gtk_combo_box_text_new();
        for (const auto& choice : render_distance_options::choices)
            gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(combo), choice.id, choice.label);
        gtk_combo_box_set_active_id(GTK_COMBO_BOX(combo),
            render_distance_options::choice(overrideValue ? overrideValue : saved.c_str()).id);
        gtk_widget_set_sensitive(combo, overrideValue == nullptr);
        if (overrideValue) gtk_widget_set_tooltip_text(combo, option.environment);
        row(panel, option.label, combo);
        selectors[i] = combo;
    }
    gtk_widget_show_all(dialog);
    if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT) {
        for (int i = 0; i < render_distance_options::SettingCount; ++i) {
            if (gtk_widget_get_sensitive(selectors[i]))
                app.set(render_distance_options::options[i].key,
                    gtk_combo_box_get_active_id(GTK_COMBO_BOX(selectors[i])));
        }
    }
    gtk_widget_destroy(dialog);
}
std::filesystem::path shader_root() {
    return std::filesystem::absolute(std::filesystem::path(g_get_user_data_dir()) /
        "freelancer/graphics/hd-45145d95");
}
struct PostprocessingEffect {
    const char* id;
    const char* label;
};
constexpr PostprocessingEffect postprocessingEffects[] = {
    {"Colourfulness", "Colour saturation"},
    {"FakeHDR", "Fake HDR"},
    {"MagicBloom", "Bloom"},
    {"Tonemap", "Tonemap"},
    {"cas", "CAS sharpening"},
    {"Deband", "Deband"},
};
using EffectSelection = std::array<bool, std::size(postprocessingEffects)>;
using EffectControls = std::array<GtkWidget*, std::size(postprocessingEffects)>;

EffectSelection preset_effects(const std::string& preset) {
    if (preset == "hd")
        return {true, true, true, true, true, true};
    return {false, false, false, false, preset == "cas", false};
}
constexpr std::pair<const char*, const char*> postprocessingPresets[] = {
    {"HD Edition preset", "hd"},
    {"CAS only", "cas"},
    {"Off", "off"},
};

EffectSelection selected_effects(Launcher& app) {
    if (g_key_file_has_key(app.config, "Launcher", "postprocessing_effects", nullptr)) {
        const std::string saved = ":" + app.get("postprocessing_effects", "") + ":";
        EffectSelection selection{};
        for (std::size_t i = 0; i < selection.size(); ++i)
            selection[i] = saved.find(std::string(":") + postprocessingEffects[i].id + ":") != std::string::npos;
        return selection;
    }
    const auto legacy = app.get("postprocessing", "off");
    if (legacy == "hd")
        return {true, true, false, true, true, true};
    return preset_effects(legacy == "hd-bloom" ? "hd" : legacy);
}
std::string effect_list(const EffectSelection& selection) {
    std::string effects;
    for (std::size_t i = 0; i < selection.size(); ++i) {
        if (!selection[i]) continue;
        if (!effects.empty()) effects += ':';
        effects += postprocessingEffects[i].id;
    }
    return effects;
}
const std::pair<const char*, const char*>* matching_preset(const EffectSelection& selection) {
    for (const auto& preset : postprocessingPresets) {
        if (selection == preset_effects(preset.second))
            return &preset;
    }
    return nullptr;
}
void update_postprocessing_button(Launcher& app) {
    const auto* preset = matching_preset(selected_effects(app));
    const auto caption = std::string(preset ? preset->first : "Custom") + "…";
    gtk_button_set_label(GTK_BUTTON(app.postprocessing), caption.c_str());
}
struct PostprocessingControls {
    GtkWidget* preset;
    EffectControls checks{};
    bool updating = false;

    EffectSelection selection() const {
        EffectSelection values{};
        for (std::size_t i = 0; i < checks.size(); ++i)
            values[i] = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(checks[i]));
        return values;
    }
};
void select_postprocessing(GtkButton*, gpointer opaque) {
    auto& app = *static_cast<Launcher*>(opaque);
    auto* dialog = gtk_dialog_new_with_buttons("Postprocessing", GTK_WINDOW(app.window),
        static_cast<GtkDialogFlags>(GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT),
        "Cancel", GTK_RESPONSE_CANCEL, "Apply", GTK_RESPONSE_ACCEPT, nullptr);
    gtk_dialog_set_default_response(GTK_DIALOG(dialog), GTK_RESPONSE_ACCEPT);
    auto* content = gtk_dialog_get_content_area(GTK_DIALOG(dialog));
    gtk_box_set_spacing(GTK_BOX(content), 6);
    gtk_container_set_border_width(GTK_CONTAINER(content), 12);
    add_project_link(content, "https://github.com/FLHDE/freelancer-hd-edition/releases/tag/0.7.1",
                     "Freelancer: HD Edition 0.7.1", "by the HD Edition team");

    PostprocessingControls controls{gtk_combo_box_text_new()};
    auto* presetBox = GTK_COMBO_BOX_TEXT(controls.preset);
    for (const auto& [label, id] : postprocessingPresets)
        gtk_combo_box_text_append(presetBox, id, label);
    gtk_combo_box_text_append(presetBox, "custom", "Custom");
    const auto selection = selected_effects(app);
    const auto* preset = matching_preset(selection);
    gtk_combo_box_set_active_id(GTK_COMBO_BOX(controls.preset), preset ? preset->second : "custom");
    gtk_box_pack_start(GTK_BOX(content), controls.preset, FALSE, FALSE, 0);

    auto* effects = gtk_grid_new();
    gtk_grid_set_column_homogeneous(GTK_GRID(effects), TRUE);
    gtk_grid_set_column_spacing(GTK_GRID(effects), 12);
    gtk_box_pack_start(GTK_BOX(content), effects, FALSE, FALSE, 0);
    int hdIndex = 0;
    for (std::size_t i = 0; i < controls.checks.size(); ++i) {
        const auto& effect = postprocessingEffects[i];
        const bool native = std::strcmp(effect.id, "cas") == 0;
        auto* check = gtk_check_button_new_with_label(native ? "CAS sharpening (native)" : effect.label);
        controls.checks[i] = check;
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(check), selection[i]);
        if (std::strcmp(effect.id, "MagicBloom") == 0)
            gtk_widget_set_tooltip_text(check, "Bloom can brighten interface text.");
        if (native) {
            gtk_widget_set_tooltip_text(check, "Included in the HD Edition preset.");
            gtk_box_pack_start(GTK_BOX(content), check, FALSE, FALSE, 0);
        } else {
            gtk_grid_attach(GTK_GRID(effects), check, hdIndex % 2, hdIndex / 2, 1, 1);
            ++hdIndex;
        }
        g_signal_connect(check, "toggled", G_CALLBACK(+[](GtkToggleButton*, gpointer data) {
            auto& controls = *static_cast<PostprocessingControls*>(data);
            if (controls.updating) return;
            const auto* preset = matching_preset(controls.selection());
            controls.updating = true;
            gtk_combo_box_set_active_id(GTK_COMBO_BOX(controls.preset), preset ? preset->second : "custom");
            controls.updating = false;
        }), &controls);
    }
    g_signal_connect(controls.preset, "changed", G_CALLBACK(+[](GtkComboBox* combo, gpointer data) {
        auto& controls = *static_cast<PostprocessingControls*>(data);
        const char* id = gtk_combo_box_get_active_id(combo);
        if (controls.updating || !id || std::strcmp(id, "custom") == 0) return;
        const auto values = preset_effects(id);
        controls.updating = true;
        for (std::size_t i = 0; i < controls.checks.size(); ++i)
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(controls.checks[i]), values[i]);
        controls.updating = false;
    }), &controls);

    gtk_widget_show_all(dialog);
    if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT) {
        app.set("postprocessing_effects", effect_list(controls.selection()));
        update_postprocessing_button(app);
    }
    gtk_widget_destroy(dialog);
}
bool external_dxvk_config() {
    return std::getenv("DXVK_CONFIG") || std::getenv("DXVK_CONFIG_FILE") ||
        std::filesystem::is_regular_file("dxvk.conf");
}
int frame_limit(const char* value) {
    if (!value || !*value) return 0;
    char* end = nullptr;
    const auto number = std::strtol(value, &end, 10);
    return end && !*end && number >= 0 && number <= 1000 ? static_cast<int>(number) : 0;
}
void configure_presentation(Launcher& app) {
    if (external_dxvk_config()) return;
    const char* requestedSync = std::getenv("FREELANCER_VSYNC");
    const std::string sync = requestedSync ? requestedSync : app.get("vsync", "-1");
    const char* requestedLimit = std::getenv("FREELANCER_MAX_FPS");
    const int limit = frame_limit(requestedLimit ? requestedLimit : app.get("max_fps", "0").c_str());
    std::string configuration;
    if (sync == "0" || sync == "1") configuration = "d3d9.presentInterval = " + sync + ";";
    if (limit > 0) configuration += "dxvk.maxFrameRate = " + std::to_string(limit) + ";";
    if (!configuration.empty()) setenv("DXVK_CONFIG", configuration.c_str(), 1);
}
bool write_postprocessing_config(const std::string& path, const std::string& text) {
    GError* error = nullptr;
    if (g_file_set_contents(path.c_str(), text.c_str(), text.size(), &error))
        return true;
    std::fprintf(stderr, "freelancer: %s\n", error->message);
    g_clear_error(&error);
    return false;
}
bool configure_postprocessing(Launcher& app) {
    const auto effects = effect_list(selected_effects(app));
    if (effects.empty()) return true;
    const auto payload = std::filesystem::path(app.executable).parent_path().parent_path();
    const auto layers = payload / "vulkan/explicit_layer.d";
    if (!std::filesystem::is_regular_file(layers / "vkBasalt.json")) {
        std::fputs("freelancer: this runtime has no postprocessing layer\n", stderr);
        return false;
    }
    const auto settings = std::filesystem::path(app.configPath).parent_path();
    const auto configuration = (settings / "launcher-vkbasalt.conf").string();
    std::string preset = "effects = " + effects + "\n";
    if (effects == "cas") {
        preset += "casSharpness = 0.8\n";
    } else {
        const auto cached = shader_root() / "vkBasalt.conf";
        if (!std::filesystem::is_regular_file(cached)) {
            std::fputs("freelancer: open the launcher to install the HD shader preset\n", stderr);
            return false;
        }
        gchar* text = nullptr;
        GError* error = nullptr;
        if (!g_file_get_contents(cached.c_str(), &text, nullptr, &error)) {
            std::fprintf(stderr, "freelancer: %s\n", error->message);
            g_clear_error(&error);
            return false;
        }
        // Keep shader paths and preset parameters, replacing the effects line.
        const char* rest = std::strchr(text, '\n');
        if (!g_str_has_prefix(text, "effects = ") || rest == nullptr) {
            std::fputs("freelancer: invalid cached HD shader preset\n", stderr);
            g_free(text);
            return false;
        }
        preset += rest + 1;
        g_free(text);
    }
    if (!write_postprocessing_config(configuration, preset))
        return false;
    const char* oldPath = std::getenv("VK_ADD_LAYER_PATH");
    const std::string layerPath = layers.string() + (oldPath && *oldPath ? std::string(":") + oldPath : "");
    setenv("VK_ADD_LAYER_PATH", layerPath.c_str(), 1);
    const char* oldLayers = std::getenv("VK_INSTANCE_LAYERS");
    const std::string name = "VK_LAYER_VKBASALT_post_processing";
    const std::string previous = oldLayers ? oldLayers : "";
    const bool alreadyEnabled = (":" + previous + ":").find(":" + name + ":") != std::string::npos;
    const std::string enabled = alreadyEnabled ? previous : previous.empty() ? name : previous + ":" + name;
    setenv("VK_INSTANCE_LAYERS", enabled.c_str(), 1);
    setenv("ENABLE_VKBASALT", "1", 0);
    setenv("VKBASALT_CONFIG_FILE", configuration.c_str(), 0);
    const char* log = std::getenv("FREELANCER_LOG_LEVEL");
    setenv("VKBASALT_LOG_LEVEL", log ? log : "warn", 0);
    return true;
}
void start(GtkButton*, gpointer opaque) {
    auto& app = *static_cast<Launcher*>(opaque);
    const char* data = gtk_entry_get_text(GTK_ENTRY(app.data));
    if (!std::filesystem::is_directory(data)) {
        gtk_label_set_text(GTK_LABEL(app.status), "Choose an installed DATA directory.");
        return;
    }
    const auto game = hd_game_path(data);
    if (hd_recovery_needed(game)) {
        run_jobs(app, {{"python3", hd_installer(app), "--game", game.string(), "--recover"}},
                 "HD component files updated.");
        app.launchAfterJob = app.installer != nullptr;
        return;
    }
    app.set("data", data);
    app.set("language", gtk_combo_box_get_active(GTK_COMBO_BOX(app.language)) == 1 ? "ru" : "en");
    app.set("fullscreen", gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(app.fullscreen)) ? "true" : "false");
    if (gtk_widget_get_sensitive(app.gamepad))
        app.set("gamepad", gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(app.gamepad)) ? "1" : "0");
    if (gtk_widget_get_sensitive(app.walkMode))
        app.set("walk_mode", gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(app.walkMode)) ? "1" : "0");
    if (gtk_widget_get_sensitive(app.mouseWheelScroll))
        app.set("mouse_wheel_scroll", gtk_toggle_button_get_active(
            GTK_TOGGLE_BUTTON(app.mouseWheelScroll)) ? "1" : "0");
    const gchar* mode = gtk_combo_box_get_active_id(GTK_COMBO_BOX(app.resolution));
    app.set("resolution", mode ? mode : "current");
    const gchar* samples = gtk_combo_box_get_active_id(GTK_COMBO_BOX(app.multisample));
    app.set("multisample", samples ? samples : "0");
    const gchar* anisotropy = gtk_combo_box_get_active_id(GTK_COMBO_BOX(app.anisotropy));
    app.set("anisotropy", anisotropy ? anisotropy : "0");
    const gchar* logLevel = gtk_combo_box_get_active_id(GTK_COMBO_BOX(app.logging));
    app.set("log_level", logLevel ? logLevel : "warn");
    const gchar* sync = gtk_combo_box_get_active_id(GTK_COMBO_BOX(app.vsync));
    app.set("vsync", sync ? sync : "-1");
    app.set("max_fps", std::to_string(gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(app.frameLimit))));
    if (app.postprocessing) {
        const auto effects = effect_list(selected_effects(app));
        if (!effects.empty() && effects != "cas" &&
            !std::filesystem::is_regular_file(shader_root() / "vkBasalt.conf")) {
            const auto installer = std::filesystem::path(app.executable).parent_path().parent_path() /
                "tools/install_hd_shaders.py";
            run_jobs(app, {{"python3", installer.string(), "--destination", shader_root().string()}},
                     "HD shader preset installed.");
            app.launchAfterJob = app.installer != nullptr;
            return;
        }
    }


    const auto parent = std::filesystem::path(app.configPath).parent_path();
    if (g_mkdir_with_parents(parent.c_str(), 0700) != 0) {
        gtk_label_set_text(GTK_LABEL(app.status), "Cannot create the settings directory.");
        return;
    }
    gsize length = 0;
    gchar* text = g_key_file_to_data(app.config, &length, nullptr);
    GError* error = nullptr;
    const bool saved = g_file_set_contents(app.configPath.c_str(), text, length, &error);
    g_free(text);
    if (!saved) {
        gtk_label_set_text(GTK_LABEL(app.status), error->message);
        g_clear_error(&error);
        return;
    }
    if (!std::getenv("FREELANCER_ANISOTROPY"))
        setenv("FREELANCER_ANISOTROPY", app.get("anisotropy", "0").c_str(), 1);
    app.play = true;
    gtk_widget_destroy(app.window);
}
void browse(GtkButton*, gpointer opaque) {
    auto& app = *static_cast<Launcher*>(opaque);
    auto* dialog = gtk_file_chooser_dialog_new("Choose game DATA", GTK_WINDOW(app.window),
        GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER, "Cancel", GTK_RESPONSE_CANCEL,
        "Select", GTK_RESPONSE_ACCEPT, nullptr);
    if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT) {
        gchar* path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dialog));
        gtk_entry_set_text(GTK_ENTRY(app.data), path);
        g_free(path);
    }
    gtk_widget_destroy(dialog);
}
int execute(Launcher& app) {
    std::vector<char*> args{app.executable.data()};
    for (auto& arg : app.arguments) args.push_back(arg.data());
    args.push_back(nullptr);
    execv(app.executable.c_str(), args.data());
    std::fprintf(stderr, "freelancer launcher: %s: %s\n", app.executable.c_str(), std::strerror(errno));
    return 1;
}
int play_saved(Launcher& app) {
    if (!app.explicitData && !app.get("data", "").empty())
        setenv("FREELANCER_DATA", app.get("data", "").c_str(), 1);
    if (!app.explicitLanguage) setenv("FREELANCER_LANGUAGE", app.get("language", "en").c_str(), 1);
    bool hasWindowMode = false, hasResolution = false;
    for (const auto& arg : app.arguments) {
        hasWindowMode |= arg == "+F" || arg == "-F" || arg == "+W" || arg == "-W";
        hasResolution |= arg.size() > 2 && (arg[0] == '+' || arg[0] == '-') && arg[1] == 'M';
    }
    if (!hasWindowMode) app.arguments.push_back(app.get("fullscreen", "true") == "true" ? "-F" : "+F");
    if (!hasResolution && app.get("resolution", "current") != "current")
        setenv("FREELANCER_RESOLUTION", app.get("resolution", "current").c_str(), 1);
    if (!std::getenv("FREELANCER_LOG_LEVEL"))
        setenv("FREELANCER_LOG_LEVEL", app.get("log_level", "warn").c_str(), 1);
    if (!std::getenv("FREELANCER_MSAA"))
        setenv("FREELANCER_MSAA", app.get("multisample", "0").c_str(), 1);
    if (!std::getenv("FREELANCER_ANISOTROPY"))
        setenv("FREELANCER_ANISOTROPY", saved_anisotropy(app).c_str(), 1);
    for (const auto& option : ui_improvements::options)
        setenv(option.environment, app.get(option.key, "0").c_str(), 0);
    setenv("FREELANCER_GAMEPAD", app.get("gamepad", "0").c_str(), 0);
    setenv("FREELANCER_WALK_MODE", app.get("walk_mode", "0").c_str(), 0);
    setenv("FREELANCER_MOUSE_WHEEL_SCROLL", app.get("mouse_wheel_scroll", "1").c_str(), 0);
    for (const auto& option : render_distance_options::options)
        setenv(option.environment, app.get(option.key, "100").c_str(), 0);
    configure_presentation(app);
    if (!configure_postprocessing(app)) return 1;
    g_key_file_free(app.config);
    return execute(app);
}

}
int main(int argc, char** argv) {
    Launcher app;
    app.executable = (std::filesystem::canonical("/proc/self/exe").parent_path() / "freelancer").string();
    bool bypass = !std::getenv("DISPLAY") && !std::getenv("WAYLAND_DISPLAY");
    bool useSaved = false;
    std::string requestedData, requestedLanguage;
    if (const char* value = std::getenv("FREELANCER_DATA")) requestedData = value;
    if (const char* value = std::getenv("FREELANCER_LANGUAGE")) requestedLanguage = value;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--no-launcher") { bypass = true; useSaved = true; setenv("FREELANCER_NO_LAUNCHER", "1", 1); continue; }
        if (arg == "--launcher") continue;
        if (arg == "--version" || arg == "--help" || arg == "--check-data") bypass = true;
        if (arg == "--help") {
            std::puts("Launcher: --no-launcher uses saved selections without opening a window.\n"
                      "          --launcher opens the launcher before starting the game.\n");
            std::fflush(stdout);
        }
        app.arguments.push_back(arg);
        if ((arg == "--data" || arg == "--language") && i + 1 < argc) {
            (arg == "--data" ? requestedData : requestedLanguage) = argv[++i];
            app.arguments.push_back(argv[i]);
        } else if (arg.rfind("--data=", 0) == 0) requestedData = arg.substr(7);
        else if (arg.rfind("--language=", 0) == 0) requestedLanguage = arg.substr(11);
    }
    if (bypass && !useSaved) return execute(app);
    app.explicitData = !requestedData.empty();
    app.explicitLanguage = !requestedLanguage.empty();
    app.configPath = std::string(g_get_user_config_dir()) + "/freelancer/launcher.ini";
    g_key_file_load_from_file(app.config, app.configPath.c_str(), G_KEY_FILE_KEEP_COMMENTS, nullptr);
    if (bypass) {
        const auto game = hd_game_path(app.explicitData ? requestedData : app.get("data", ""));
        if (hd_recovery_needed(game)) {
            const auto installer = hd_installer(app);
            GError* error = nullptr;
            auto* process = g_subprocess_new(G_SUBPROCESS_FLAGS_NONE, &error,
                "python3", installer.c_str(), "--game", game.c_str(), "--recover", nullptr);
            const bool ok = process && g_subprocess_wait_check(process, nullptr, &error);
            g_clear_object(&process);
            if (!ok) {
                std::fprintf(stderr, "freelancer launcher: %s\n", error->message);
                g_clear_error(&error);
                return 1;
            }
        }
        return play_saved(app);
    }
    // SDL video state is queried and released before any GTK display is
    // opened so the two libraries never share display-handling state.
    if (!initialize_pixbuf(app.executable)) {
        std::fputs("freelancer launcher: cannot initialize the bundled GTK loader cache\n", stderr);
        return 2;
    }
    const auto fullscreenModes = primaryFullscreenModes();
    if (!gtk_init_check(nullptr, nullptr)) {
        std::fputs("freelancer launcher: cannot open the display; use --no-launcher\n", stderr);
        return 2;
    }
    app.window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(app.window), "Freelancer");
    gtk_window_set_default_size(GTK_WINDOW(app.window), 620, 360);
    gtk_container_set_border_width(GTK_CONTAINER(app.window), 20);
    auto* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
    gtk_container_add(GTK_CONTAINER(app.window), box);
    auto* heading = gtk_label_new(nullptr);
    gtk_label_set_markup(GTK_LABEL(heading), "<big><b>Freelancer</b></big>");
    gtk_widget_set_halign(heading, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(box), heading, FALSE, FALSE, 0);
    auto* pathRow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    app.data = gtk_entry_new();
    const std::string defaultData = std::string(g_get_user_data_dir()) + "/freelancer/game/DATA";
    gtk_entry_set_text(GTK_ENTRY(app.data), app.explicitData ? requestedData.c_str() : app.get("data", defaultData.c_str()).c_str());
    gtk_box_pack_start(GTK_BOX(pathRow), app.data, TRUE, TRUE, 0);
    auto* choose = gtk_button_new_with_label("Browse…");
    gtk_box_pack_start(GTK_BOX(pathRow), choose, FALSE, FALSE, 0);
    row(box, "Game DATA", pathRow);
    gtk_widget_set_sensitive(pathRow, !app.explicitData);
    g_signal_connect(choose, "clicked", G_CALLBACK(browse), &app);
    app.language = gtk_combo_box_text_new();
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(app.language), "English");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(app.language), "Русский");
    gtk_combo_box_set_active(GTK_COMBO_BOX(app.language), (app.explicitLanguage ? requestedLanguage : app.get("language", "en")) == "ru" ? 1 : 0);
    row(box, "Language", app.language);
    gtk_widget_set_sensitive(app.language, !app.explicitLanguage);
    app.fullscreen = gtk_check_button_new_with_label("Fullscreen");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(app.fullscreen), app.get("fullscreen", "true") == "true");
    row(box, "Window mode", app.fullscreen);
    app.resolution = gtk_combo_box_text_new();
    const std::string savedResolution = app.get("resolution", "current");
    const auto entries = display_modes::mergeLists(fullscreenModes,
                                                   display_modes::defaultWindowedModes(),
                                                   savedResolution);
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(app.resolution), "current", "Current game setting");
    for (const auto& mode : entries) {
        const std::string id = display_modes::format(mode);
        gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(app.resolution), id.c_str(), id.c_str());
    }
    if (!gtk_combo_box_set_active_id(GTK_COMBO_BOX(app.resolution), savedResolution.c_str()))
        gtk_combo_box_set_active(GTK_COMBO_BOX(app.resolution), 0);
    row(box, "Resolution", app.resolution);
    app.multisample = gtk_combo_box_text_new();
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(app.multisample), "0", "Off");
    for (const char* samples : {"2", "4", "8", "16"}) {
        const std::string label = std::string(samples) + "×";
        gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(app.multisample), samples, label.c_str());
    }
    const char* requestedSamples = std::getenv("FREELANCER_MSAA");
    if (!gtk_combo_box_set_active_id(GTK_COMBO_BOX(app.multisample),
            requestedSamples ? requestedSamples : app.get("multisample", "0").c_str()))
        gtk_combo_box_set_active(GTK_COMBO_BOX(app.multisample), 0);
    gtk_widget_set_sensitive(app.multisample, requestedSamples == nullptr);
    gtk_widget_set_tooltip_text(app.multisample, "The renderer uses the highest supported count up to your selection.");
    row(box, "Anti-aliasing", app.multisample);
    app.anisotropy = gtk_combo_box_text_new();
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(app.anisotropy), "0", "Off");
    const char* explicitAnisotropy = std::getenv("FREELANCER_ANISOTROPY");
    const std::string selection = explicitAnisotropy ? explicitAnisotropy : saved_anisotropy(app);
    for (const char* level : {"2", "4", "8", "16"}) {
        const std::string label = std::string(level) + "×";
        gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(app.anisotropy), level, label.c_str());
    }
    if (!gtk_combo_box_set_active_id(GTK_COMBO_BOX(app.anisotropy), selection.c_str())) {
        char* end = nullptr;
        const long level = std::strtol(selection.c_str(), &end, 10);
        if (end != selection.c_str() && !*end && level >= 2 && level <= 16) {
            const std::string label = selection + "×";
            gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(app.anisotropy), selection.c_str(), label.c_str());
            gtk_combo_box_set_active_id(GTK_COMBO_BOX(app.anisotropy), selection.c_str());
        } else gtk_combo_box_set_active(GTK_COMBO_BOX(app.anisotropy), 0);
    }
    gtk_widget_set_sensitive(app.anisotropy, explicitAnisotropy == nullptr);
    row(box, "Anisotropic filtering", app.anisotropy);
    app.logging = gtk_combo_box_text_new();
    const char* explicitLogLevel = std::getenv("FREELANCER_LOG_LEVEL");
    const std::string requestedLogLevel = explicitLogLevel ? explicitLogLevel : app.get("log_level", "warn");
    const char* const logIds[] = {"error", "warn", "info", "debug", "trace"};
    const char* const logLabels[] = {"Error", "Warnings", "Info", "Debug", "Trace"};
    for (std::size_t n = 0; n < 5; ++n)
        gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(app.logging), logIds[n], logLabels[n]);
    // The engine treats any unrecognized value as the default (Warnings), so an
    // unknown saved or environment value shows that selection too.
    if (!gtk_combo_box_set_active_id(GTK_COMBO_BOX(app.logging), requestedLogLevel.c_str()))
        gtk_combo_box_set_active_id(GTK_COMBO_BOX(app.logging), "warn");
    gtk_widget_set_sensitive(app.logging, explicitLogLevel == nullptr);
    gtk_widget_set_tooltip_text(app.logging,
        explicitLogLevel ? "Overridden by FREELANCER_LOG_LEVEL in the environment." :
        "Engine log verbosity (FREELANCER_LOG_LEVEL).");
    row(box, "Logging", app.logging);
    const bool externalPresentation = external_dxvk_config();
    const char* explicitSync = std::getenv("FREELANCER_VSYNC");
    app.vsync = gtk_combo_box_text_new();
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(app.vsync), "-1", "Game default");
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(app.vsync), "0", "Off");
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(app.vsync), "1", "On");
    if (!gtk_combo_box_set_active_id(GTK_COMBO_BOX(app.vsync),
            explicitSync ? explicitSync : app.get("vsync", "-1").c_str()))
        gtk_combo_box_set_active_id(GTK_COMBO_BOX(app.vsync), "-1");
    gtk_widget_set_sensitive(app.vsync, !externalPresentation && !explicitSync);
    gtk_widget_set_tooltip_text(app.vsync, externalPresentation ?
        "Controlled by your DXVK configuration." : "Vertical synchronization; Game default keeps the game's request.");
    row(box, "VSync", app.vsync);
    const char* explicitLimit = std::getenv("FREELANCER_MAX_FPS");
    app.frameLimit = gtk_spin_button_new_with_range(0, 1000, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(app.frameLimit),
        frame_limit(explicitLimit ? explicitLimit : app.get("max_fps", "0").c_str()));
    gtk_widget_set_sensitive(app.frameLimit, !externalPresentation && !explicitLimit);
    gtk_widget_set_tooltip_text(app.frameLimit, externalPresentation ?
        "Controlled by your DXVK configuration." : "Maximum frames per second; 0 disables the launcher limit.");
    row(box, "FPS limit (0 = off)", app.frameLimit);

    const auto layerManifest = std::filesystem::path(app.executable).parent_path().parent_path() /
        "vulkan/explicit_layer.d/vkBasalt.json";
    if (std::filesystem::is_regular_file(layerManifest)) {
        app.postprocessing = gtk_button_new();
        update_postprocessing_button(app);
        g_signal_connect(app.postprocessing, "clicked", G_CALLBACK(select_postprocessing), &app);
        gtk_widget_set_tooltip_text(app.postprocessing, "HD effects are downloaded on first use.");
        row(box, "Postprocessing", app.postprocessing);
    }



    app.gamepad = gtk_check_button_new_with_label("Gamepad flight controls (experimental)");
    const char* explicitGamepad = std::getenv("FREELANCER_GAMEPAD");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(app.gamepad),
        explicitGamepad ? std::strcmp(explicitGamepad, "1") == 0 : app.get("gamepad", "0") == "1");
    gtk_widget_set_sensitive(app.gamepad, explicitGamepad == nullptr);
    gtk_box_pack_start(GTK_BOX(box), app.gamepad, FALSE, FALSE, 0);

    app.walkMode = gtk_check_button_new_with_label("Walk mode in bases (experimental)");
    const char* explicitWalk = std::getenv("FREELANCER_WALK_MODE");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(app.walkMode),
        explicitWalk ? std::strcmp(explicitWalk, "1") == 0 : app.get("walk_mode", "0") == "1");
    gtk_widget_set_sensitive(app.walkMode, explicitWalk == nullptr);
    gtk_widget_set_tooltip_text(app.walkMode, explicitWalk ?
        "Controlled by FREELANCER_WALK_MODE." :
        "Adds a button to toggle walking in supported base rooms.");
    gtk_box_pack_start(GTK_BOX(box), app.walkMode, FALSE, FALSE, 0);

    app.mouseWheelScroll = gtk_check_button_new_with_label("Mouse wheel scrolling in menus");
    const char* explicitWheelScroll = std::getenv("FREELANCER_MOUSE_WHEEL_SCROLL");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(app.mouseWheelScroll),
        explicitWheelScroll ? std::strcmp(explicitWheelScroll, "0") != 0
                            : app.get("mouse_wheel_scroll", "1") != "0");
    gtk_widget_set_sensitive(app.mouseWheelScroll, explicitWheelScroll == nullptr);
    gtk_box_pack_start(GTK_BOX(box), app.mouseWheelScroll, FALSE, FALSE, 0);

    app.status = gtk_label_new("Choose settings, then Play. Command-line options take priority.");
    gtk_label_set_line_wrap(GTK_LABEL(app.status), TRUE);
    gtk_widget_set_halign(app.status, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(box), app.status, TRUE, TRUE, 0);
    app.progress = gtk_progress_bar_new();
    gtk_box_pack_start(GTK_BOX(box), app.progress, FALSE, FALSE, 0);
    app.installButton = gtk_button_new_with_label("Install game data from ISO…");
    gtk_box_pack_start(GTK_BOX(box), app.installButton, FALSE, FALSE, 0);
    g_signal_connect(app.installButton, "clicked", G_CALLBACK(install), &app);
    const auto packIndex = std::filesystem::path(app.executable).parent_path().parent_path() / "tools/hd_packs.ini";
    if (std::filesystem::is_regular_file(packIndex)) {
        app.packsButton = gtk_button_new_with_label("HD components…");
        gtk_box_pack_start(GTK_BOX(box), app.packsButton, FALSE, FALSE, 0);
        g_signal_connect(app.packsButton, "clicked", G_CALLBACK(select_packs), &app);
    }
    auto* enhancements = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_box_pack_start(GTK_BOX(box), enhancements, FALSE, FALSE, 0);
    auto* drawDistance = gtk_button_new_with_label("Draw distance…");
    gtk_box_pack_start(GTK_BOX(enhancements), drawDistance, TRUE, TRUE, 0);
    g_signal_connect(drawDistance, "clicked", G_CALLBACK(select_draw_distance), &app);
    auto* flsharp = gtk_button_new_with_label("FLSharp…");
    gtk_box_pack_start(GTK_BOX(enhancements), flsharp, TRUE, TRUE, 0);
    g_signal_connect(flsharp, "clicked", G_CALLBACK(select_flsharp), &app);
    auto* buttons = gtk_button_box_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_button_box_set_layout(GTK_BUTTON_BOX(buttons), GTK_BUTTONBOX_END);
    auto* cancelButton = gtk_button_new_with_label("Cancel");
    auto* play = gtk_button_new_with_label("Play");
    gtk_container_add(GTK_CONTAINER(buttons), cancelButton);
    gtk_container_add(GTK_CONTAINER(buttons), play);
    gtk_widget_set_can_default(play, TRUE);
    gtk_window_set_default(GTK_WINDOW(app.window), play);
    gtk_entry_set_activates_default(GTK_ENTRY(app.data), TRUE);
    gtk_box_pack_start(GTK_BOX(box), buttons, FALSE, FALSE, 0);
    app.playButton = play;
    g_signal_connect(cancelButton, "clicked", G_CALLBACK(cancel), &app);
    g_signal_connect(app.window, "delete-event", G_CALLBACK(closing), &app);
    g_signal_connect(play, "clicked", G_CALLBACK(start), &app);
    g_signal_connect(app.window, "destroy", G_CALLBACK(gtk_main_quit), nullptr);
    gtk_widget_show_all(app.window);
    gtk_widget_grab_focus(app.data);
    gtk_main();
    if (!app.play) return 0;
    return play_saved(app);
}
