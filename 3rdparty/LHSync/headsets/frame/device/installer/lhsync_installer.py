#!/usr/bin/env python3
"""LHSync installer for the Steam Frame: a window around the headset part's install.sh and uninstall.sh.

Install downloads LHSync-frame.tar.gz from the latest release, or takes a LHSync-frame.tar.gz the user picks, unpacks
LHSync-frame/ and runs its install.sh on the headset: lhsyncd as the systemd user service lhsync.service, the
lhsync_frame driver registered with the headset's SteamVR. Uninstall runs package/uninstall.sh. Status shows the lines
of `lhsyncd --check`. Inside Flatpak, the scripts and lhsyncd run on the host through flatpak-spawn --host.
"""
import os
import re
import shutil
import subprocess
import tarfile
import threading
import urllib.request

import gi

gi.require_version("Gtk", "4.0")
gi.require_version("Adw", "1")
from gi.repository import Adw, Gio, GLib, Gtk  # noqa: E402

APP_ID = "io.github.LHSync.LHSync.Installer"
PART = "LHSync-frame.tar.gz"
LATEST = f"https://github.com/LHSync/LHSync/releases/latest/download/{PART}"
# The Flatpak installs this file and package/uninstall.sh in the layout of the source tree.
UNINSTALL = os.path.join(os.path.dirname(os.path.realpath(__file__)), "..", "package", "uninstall.sh")
STEAMVR = "/opt/steamvr"
VRPATHREG = f"{STEAMVR}/bin/linuxarm64/vrpathreg"
SERVICE = "lhsync.service"
DRIVER = "lhsync_frame"
LHSYNCD = os.path.join(os.path.expanduser("~"), ".local", "share", "lhsync", "lhsyncd")
# install.sh runs on the host: it is unpacked where the host sees the same path (in Flatpak ~/.var/app/<id>/cache).
WORK = os.path.join(GLib.get_user_cache_dir(), "lhsync-installer")
# Desktop Mode is a Plasma session nested in Game Mode with XDG_RUNTIME_DIR=/run/user/<uid>/nested_plasma and its own
# session bus; flatpak-spawn passes that value on.
HOST = [*(["flatpak-spawn", "--host"] if os.path.exists("/.flatpak-info") else []),
        "env", f"XDG_RUNTIME_DIR=/run/user/{os.getuid()}"]


class Failure(Exception):
    pass


def host(*argv):
    return subprocess.run([*HOST, *argv], capture_output=True, text=True)


def status():
    """(SteamVR found, (service enabled, service active), driver registered, lines of lhsyncd --check), from the host."""
    steamvr = host("test", "-x", VRPATHREG).returncode == 0
    enabled = host("systemctl", "--user", "is-enabled", SERVICE).stdout.strip()
    active = host("systemctl", "--user", "is-active", SERVICE).stdout.strip()
    drivers = host(VRPATHREG, "show").stdout if steamvr else ""
    registered = re.search(rf"^\s*{DRIVER}\s*:", drivers, re.M) is not None
    check = []
    if host("test", "-x", LHSYNCD).returncode == 0:
        r = host(LHSYNCD, "--check")
        check = [ln for ln in (r.stdout + r.stderr).splitlines() if ln.strip()]
    return steamvr, (enabled, active), registered, check


def download(url, path):
    req = urllib.request.Request(url, headers={"User-Agent": APP_ID})
    with urllib.request.urlopen(req, timeout=60) as r, open(path + ".part", "wb") as f:
        shutil.copyfileobj(r, f, 1 << 20)
    os.replace(path + ".part", path)


def unpack(path):
    """Unpacks LHSync-frame/ from a LHSync-frame.tar.gz; returns the path of its install.sh."""
    dest = os.path.join(WORK, "package")
    shutil.rmtree(dest, ignore_errors=True)
    os.makedirs(dest)
    try:
        with tarfile.open(path, "r:gz") as t:
            t.extractall(dest, filter="data")
    except tarfile.TarError as e:
        raise Failure(f"{os.path.basename(path)} is not a {PART}: {e}") from e
    script = os.path.join(dest, "LHSync-frame", "install.sh")
    if not os.path.isfile(script):
        raise Failure(f"{os.path.basename(path)} holds no LHSync-frame/install.sh")
    return script


def row(title, subtitle=""):
    # Plain text: subtitles hold file names and error messages.
    r = Adw.ActionRow(title=title, use_markup=False)
    r.set_subtitle(subtitle)  # set after use_markup
    return r


class Window(Adw.ApplicationWindow):
    def __init__(self, app):
        super().__init__(application=app, title="LHSync", default_width=640, default_height=760)
        self.spinner = Gtk.Spinner()
        header = Adw.HeaderBar()
        header.pack_end(self.spinner)
        refresh = Gtk.Button(icon_name="view-refresh-symbolic", tooltip_text="Refresh status")
        refresh.connect("clicked", lambda _: self.refresh())
        header.pack_start(refresh)

        state = Adw.PreferencesGroup(title="On this headset")
        self.steamvr_row = row("SteamVR")
        self.service_row = row("lhsyncd service")
        self.driver_row = row(f"{DRIVER} SteamVR driver")
        self.check_row = row("Self-check")
        for r in (self.steamvr_row, self.service_row, self.driver_row, self.check_row):
            state.add(r)

        actions = Adw.PreferencesGroup(
            title="Install",
            description="Starts lhsyncd as a systemd user service and registers the lhsync_frame driver with the "
                        "headset's SteamVR, then restarts SteamVR on the headset once to load it. No root.")
        self.latest_row = row("Latest release", f"{PART} from github.com/LHSync/LHSync")
        self.file_row = row("From a file", PART)
        uninstall_row = row("Uninstall", "Stops and removes lhsyncd, unregisters the driver")
        self.install_button = self.button(self.latest_row, "Install", "suggested-action", self.on_install_latest)
        self.file_button = self.button(self.file_row, "Choose…", None, self.on_install_file)
        self.uninstall_button = self.button(uninstall_row, "Uninstall", "destructive-action", self.on_uninstall)
        for r in (self.latest_row, self.file_row, uninstall_row):
            actions.add(r)

        self.log_view = Gtk.TextView(editable=False, cursor_visible=False, monospace=True,
                                     wrap_mode=Gtk.WrapMode.WORD_CHAR, top_margin=8, bottom_margin=8,
                                     left_margin=8, right_margin=8)
        log_scroll = Gtk.ScrolledWindow(child=self.log_view, min_content_height=200, vexpand=True)
        log_scroll.add_css_class("card")

        box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=24, margin_top=24, margin_bottom=24,
                      margin_start=12, margin_end=12)
        for w in (state, actions, log_scroll):
            box.append(w)
        body = Adw.ToolbarView(content=Gtk.ScrolledWindow(child=Adw.Clamp(child=box, maximum_size=720)))
        body.add_top_bar(header)
        self.set_content(body)

        self.busy = False
        self.refresh()

    @staticmethod
    def button(row, label, style, handler):
        b = Gtk.Button(label=label, valign=Gtk.Align.CENTER)
        if style:
            b.add_css_class(style)
        b.connect("clicked", lambda _: handler())
        row.add_suffix(b)
        return b

    # Every UI change from a worker thread goes through here.
    def ui(self, fn, *args):
        def once():
            fn(*args)
            return GLib.SOURCE_REMOVE
        GLib.idle_add(once)

    def log(self, text):
        def append():
            buf = self.log_view.get_buffer()
            buf.insert(buf.get_end_iter(), text if text.endswith("\n") else text + "\n")
            self.log_view.scroll_to_mark(buf.get_insert(), 0, False, 0, 0)
        self.ui(append)

    def set_busy(self, busy):
        self.busy = busy
        self.spinner.set_spinning(busy)
        self.file_button.set_sensitive(not busy)
        self.uninstall_button.set_sensitive(not busy)
        self.install_button.set_sensitive(not busy)

    def refresh(self):
        def work():
            self.ui(self.show_status, *status())
        threading.Thread(target=work, daemon=True).start()

    def show_status(self, steamvr, service, registered, check):
        enabled, active = service
        self.steamvr_row.set_subtitle(f"Found in {STEAMVR}" if steamvr else f"Not found in {STEAMVR}")
        if enabled in ("", "not-found"):
            self.service_row.set_subtitle("Not installed")
        else:
            self.service_row.set_subtitle(
                f"{active.capitalize()}, {'starts' if enabled == 'enabled' else 'does not start'} at login")
        self.driver_row.set_subtitle("Registered" if registered else "Not registered")
        self.check_row.set_subtitle("\n".join(check) if check else "lhsyncd is not installed")

    def run(self, title, work):
        """work() on a thread, its output in the log; then the status again."""
        if self.busy:
            return
        self.set_busy(True)
        self.log(f"── {title}")

        def go():
            try:
                work()
            except Exception as e:
                self.log(f"failed: {e}")
            finally:
                self.ui(self.set_busy, False)
                self.refresh()
        threading.Thread(target=go, daemon=True).start()

    def stream(self, *argv):
        p = subprocess.Popen([*HOST, *argv], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        for line in p.stdout:
            self.log(line)
        if p.wait():
            raise Failure(f"exit status {p.returncode}")

    def install(self, path):
        script = unpack(path)
        self.log(f"unpacked {os.path.dirname(script)}")
        try:
            self.stream("sh", script)
        finally:
            # install.sh has copied its files to ~/.local/share/lhsync.
            shutil.rmtree(os.path.join(WORK, "package"), ignore_errors=True)

    def on_install_latest(self):
        def work():
            os.makedirs(WORK, exist_ok=True)
            path = os.path.join(WORK, PART)
            self.log(f"downloading {LATEST}")
            download(LATEST, path)
            try:
                self.install(path)
            finally:
                os.remove(path)
        self.run("Install the latest release", work)

    def on_install_file(self):
        archives = Gtk.FileFilter(name="LHSync headset part")
        archives.add_pattern("*.tar.gz")
        filters = Gio.ListStore.new(Gtk.FileFilter)
        filters.append(archives)
        dialog = Gtk.FileDialog(title="LHSync headset part", filters=filters, default_filter=archives)

        def chosen(d, result):
            try:
                path = d.open_finish(result).get_path()
            except GLib.Error:
                return  # cancelled
            self.run(f"Install {os.path.basename(path)}", lambda: self.install(path))
        dialog.open(self, None, chosen)

    def on_uninstall(self):
        dialog = Adw.AlertDialog(heading="Uninstall LHSync?",
                                 body="lhsyncd stops and is removed. The driver stays loaded until SteamVR on the "
                                      "headset restarts.")
        dialog.add_response("cancel", "Cancel")
        dialog.add_response("uninstall", "Uninstall")
        dialog.set_response_appearance("uninstall", Adw.ResponseAppearance.DESTRUCTIVE)
        dialog.set_close_response("cancel")

        def answered(d, result):
            if d.choose_finish(result) == "uninstall":
                with open(UNINSTALL, encoding="utf-8") as f:
                    script = f.read()
                self.run("Uninstall", lambda: self.stream("sh", "-c", script))
        dialog.choose(self, None, answered)


def main():
    app = Adw.Application(application_id=APP_ID)
    # SteamOS's portal answers the color-scheme query with a value of the wrong type; libadwaita then reads no
    # preference.
    app.connect("startup", lambda a: a.get_style_manager().set_color_scheme(Adw.ColorScheme.PREFER_DARK))
    app.connect("activate", lambda a: (a.get_active_window() or Window(a)).present())
    app.run()


if __name__ == "__main__":
    main()
