"""Small Windows front end for build.py. All file processing is local."""
from pathlib import Path
import os
import queue
import subprocess
import sys
import threading
import tkinter as tk
from tkinter import filedialog, ttk, messagebox
from tkinter.scrolledtext import ScrolledText

import build

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
SYSTEMS = {"Nintendo Switch": "switch", "PS Vita": "vita", "New Nintendo 3DS": "3ds"}
LOCAL = (HERE / "platform.txt").read_text("ascii").strip()
LABEL = next(label for label, value in SYSTEMS.items() if value == LOCAL)


def local_program(tag):
    programs = build.kit_root(ROOT) / "Programs"
    if tag == "3ds" and any((programs / code).is_dir() for code in ("ps", "gc", "xb")):
        return str(programs)
    path = build.local_program(ROOT, tag)
    return str(path) if path else ""


def command(action, tag, items):
    if items.get("output") and action not in ("inspect", "check"):
        build.guard_output(items["output"])
    if not items["pc"]:
        raise ValueError("Choose an Underground folder or image.")
    if action in ("prepare", "catalog"):
        if not items["output"]:
            raise ValueError("Choose an output parent outside the game first.")
        if items["mw"]:
            raise ValueError("Console tests use only Underground. Clear the optional Most Wanted field.")
        stem = "UG-catalog" if action == "catalog" else "UG-console-data"
        folder = Path(items["output"]) / stem
        index = 1
        while folder.exists() or folder.is_symlink() or folder.is_junction():
            index += 1
            folder = folder.with_name(f"{stem}-{index}")
        args = [str(HERE / "prepare_console.py"), "--source", items["pc"], "--out", str(folder)]
        return args + (["--catalog-only"] if action == "catalog" else [])
    args = [str(HERE / "build.py")]
    if action == "inspect":
        return [*args, "--inspect", items["pc"]]
    args.extend(["--target", tag, "--pc", items["pc"]])
    if items["mw"]:
        args.extend(["--mw", items["mw"]])
    if action == "check":
        return [*args, "--check"]
    if items["output"]:
        stem = build.output_name(tag)
        folder = Path(items["output"]) / stem
        index = 1
        while build.destination_exists(folder):
            index += 1
            folder = folder.with_name(f"{stem}-{index}")
        args.extend(["--output", str(folder)])
    if items["binary"]:
        args.extend(["--binary", items["binary"]])
    return args


class Builder:
    def __init__(self, root):
        self.root = root
        root.title("Underground | Local builder " + build.RELEASE)
        root.minsize(780, 570)
        frame = ttk.Frame(root, padding=18)
        frame.pack(fill="both", expand=True)
        frame.columnconfigure(1, weight=1)
        frame.rowconfigure(11, weight=1)
        self.messages = queue.Queue()
        self.process = False
        self.buttons = []
        self.fields = {}
        self.paths = {}
        self.platform = tk.StringVar(value=LABEL)
        self.binary_target = None
        ttk.Label(frame, text="Build a console copy", font=("Segoe UI", 17, "bold")).grid(
            row=0, column=0, columnspan=4, sticky="w", pady=(0, 10))
        ttk.Label(frame, text="Platform").grid(row=1, column=0, sticky="w")
        menu = ttk.Combobox(frame, values=list(SYSTEMS), state="readonly", textvariable=self.platform)
        menu.grid(row=1, column=1, sticky="ew")
        menu.bind("<<ComboboxSelected>>", self.hint)
        self.how = ttk.Label(frame, wraplength=740)
        self.how.grid(row=2, column=0, columnspan=4, sticky="w", pady=(7, 14))
        for row, key, label, folder, file in (
            (3, "pc", "Underground source", True, True),
            (4, "mw", "Most Wanted (optional)", True, True),
            (5, "output", "Output parent", True, False),
            (6, "binary", "Local build", False, True),
        ):
            self.fields[key] = tk.StringVar()
            ttk.Label(frame, text=label).grid(row=row, column=0, sticky="w", padx=(0, 10))
            ttk.Entry(frame, textvariable=self.fields[key], width=54).grid(
                row=row, column=1, sticky="ew", pady=4)
            if folder:
                ttk.Button(frame, text="Folder...", command=lambda k=key: self.pick(k, True)).grid(
                    row=row, column=2, padx=(5, 0))
            if file:
                ttk.Button(frame, text="Archive / image..." if key in ("pc", "mw") else "File...",
                           command=lambda k=key: self.pick(k, False)).grid(row=row, column=3, padx=5)
        self.hint()
        actions = ttk.Frame(frame)
        actions.grid(row=7, column=0, columnspan=4, sticky="ew", pady=(14, 8))
        for title, action in (("Inspect", "inspect"), ("Check inputs", "check"), ("Build", "build"),
                              ("SDK folders", "paths"), ("Python packages", "deps"), ("Instructions", "help")):
            button = ttk.Button(actions, text=title, command=lambda a=action: self.start(a))
            button.pack(side="left", padx=(0, 8))
            self.buttons.append(button)
        tests = ttk.Frame(frame)
        tests.grid(row=8, column=0, columnspan=4, sticky="w", pady=(0, 8))
        ttk.Label(tests, text="Console source tests only (no playable build)").pack(side="left", padx=(0, 8))
        for title, action in (("Catalog only", "catalog"), ("Prepare data", "prepare")):
            button = ttk.Button(tests, text=title, command=lambda a=action: self.start(a))
            button.pack(side="left", padx=(0, 8))
            self.buttons.append(button)
        self.action = None
        self.status = tk.StringVar(value="Inspect a PS2, GameCube or Xbox source to see verified targets. PC 1.4 USA is supported.")
        ttk.Label(frame, textvariable=self.status).grid(row=9, column=0, columnspan=4, sticky="w")
        self.bar = ttk.Progressbar(frame, mode="indeterminate")
        self.bar.grid(row=10, column=0, columnspan=4, sticky="ew", pady=8)
        self.log = ScrolledText(frame, height=12, width=80, font=("Consolas", 9), wrap="word")
        self.log.grid(row=11, column=0, columnspan=4, sticky="nsew")
        root.after(100, self.update)
        root.protocol("WM_DELETE_WINDOW", self.close)

    def hint(self, event=None):
        tag = SYSTEMS[self.platform.get()]
        if ((build.kit_root(ROOT) / "Programs").is_dir() and not (ROOT / ".git").exists()
                and os.environ.get("UG_BUILDER_OFFLINE") != "1"):
            where = "Clear Local build to compile current main from GitHub."
        elif tag == LOCAL:
            where = "Local source."
        elif build.local_source(ROOT, tag).exists():
            where = f"Local kit source for {tag}."
        elif build.offline_kit():
            where = f"No source in LocalSources/{tag}."
        else:
            where = "A source build fetches the other target from GitHub."
        self.how.configure(text="Console inputs require a verified local build. For PC inputs, " + {
            "switch": "use devkitPro Switch or the gameplay NRO.",
            "vita": "use VitaSDK and your GXP cache or the gameplay VPK.",
            "3ds": "use New 3DS converters. Leave Programs selected for automatic application selection.",
        }[tag] + " " + where +
            "\nOptional BMW M3 GTR from Most Wanted PC or PS2 USA Black Edition ISO. Leave blank for stock cars.")
        if self.binary_target != tag:
            self.fields["binary"].set(local_program(tag))
            self.binary_target = tag

    def pick(self, name, folder):
        if folder:
            value = filedialog.askdirectory(mustexist=True)
        else:
            ext = {"vita": "*.vpk", "switch": "*.nro", "3ds": "*.3dsx"}[SYSTEMS[self.platform.get()]]
            types = [("Archives and images", "*.zip *.iso *.7z *.gcm *.xiso"), ("All files", "*.*")]
            value = filedialog.askopenfilename(filetypes=types if name in ("pc", "mw") else [("Local build", ext)])
        if value:
            self.fields[name].set(value)

    def setup(self):
        target = SYSTEMS[self.platform.get()]
        fields = {
            "switch": [("NFSU_MSYS", "devkitPro MSYS2 root")],
            "vita": [("VITASDK", "VitaSDK"), ("DRIVE_GXP", "Vita shader cache"),
                     ("DRIVE_VITA2D_SOURCE", "Local libvita2d source")],
            "3ds": [("DEVKITPRO", "devkitPro root with devkitARM"),
                    ("UG_HOST_BIN", "MinGW bin directory")],
        }[target]
        fields.append(("UG_FFMPEG", "FFmpeg bin directory (PS2 or 3DS)"))
        popup = tk.Toplevel(self.root)
        popup.title("Build paths | " + self.platform.get())
        popup.transient(self.root)
        popup.grab_set()
        ttk.Label(popup, text="These paths apply to this window only. Leave blank for defaults.").grid(
            row=0, column=0, columnspan=3, padx=12, pady=10)
        values = {}
        for i, (key, title) in enumerate(fields, 1):
            values[key] = tk.StringVar(value=self.paths.get(key, os.getenv(key, "")))
            ttk.Label(popup, text=title).grid(row=i, column=0, sticky="w", padx=12)
            ttk.Entry(popup, textvariable=values[key], width=50).grid(row=i, column=1, pady=5)
            def browse(value=values[key]):
                folder = filedialog.askdirectory(parent=popup, mustexist=True)
                if folder:
                    value.set(folder)
            ttk.Button(popup, text="Folder...", command=browse).grid(row=i, column=2, padx=10)

        def apply():
            for key, variable in values.items():
                self.paths[key] = variable.get().strip()
            popup.destroy()

        ttk.Button(popup, text="Apply", command=apply).grid(row=len(fields) + 1, column=2, padx=10, pady=10)

    def start(self, action):
        if action == "paths":
            self.setup()
            return
        if action == "help":
            os.startfile(str(HERE / "README.md"))
            return
        tag = SYSTEMS[self.platform.get()]
        items = {k: v.get().strip() for k, v in self.fields.items()}
        if action == "deps":
            packages = "requirements.txt" if items["mw"] else "requirements-3ds.txt"
            offline = build.offline_kit()
            question = f"Install packages from builder/{packages} with pip?"
            if offline:
                question += "\nChoose a folder of local Python wheels in the next step."
            if not messagebox.askyesno("Python packages", question):
                return
            args = ["-m", "pip", "install", "-r", str(HERE / packages)]
            if offline:
                wheels = filedialog.askdirectory(title="Local Python wheels", mustexist=True)
                if not wheels:
                    return
                args.extend(["--isolated", "--no-index", "--disable-pip-version-check",
                             "--only-binary=:all:", "--find-links", wheels])
        else:
            try:
                args = command(action, tag, items)
            except ValueError as exc:
                messagebox.showerror("Missing input", str(exc))
                return
        self.log.delete("1.0", "end")
        self.action = action
        self.process = True
        self.status.set("Preparing diagnostic data only." if action in ("prepare", "catalog") else "Working. You can follow progress below.")
        self.bar.start()
        for btn in self.buttons:
            btn.configure(state="disabled")
        env = dict(os.environ, PYTHONIOENCODING="utf-8")
        if action == "deps" and offline:
            env["PIP_CONFIG_FILE"] = os.devnull
        for key, value in self.paths.items():
            if not value:
                continue
            if key in ("UG_HOST_BIN", "UG_FFMPEG"):
                if tag == "3ds" or (action in ("prepare", "check", "build") and key == "UG_FFMPEG"):
                    env["PATH"] = value + os.pathsep + env["PATH"]
            elif key != "DEVKITPRO" or tag == "3ds":
                env[key] = value
        threading.Thread(target=self.worker, args=(args, env), daemon=True).start()

    def worker(self, args, env):
        try:
            with subprocess.Popen([sys.executable, "-B", "-u", *args], stdin=subprocess.DEVNULL,
                                  stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                                  encoding="utf-8", errors="replace",
                                  env=env) as child:
                for line in child.stdout:
                    self.messages.put(line)
                self.messages.put(child.wait())
        except OSError as e:
            self.messages.put(str(e) + "\n")
            self.messages.put(1)

    def update(self):
        for _ in range(200):
            try:
                item = self.messages.get_nowait()
            except queue.Empty:
                break
            if isinstance(item, int):
                self.process = False
                self.bar.stop()
                done = ("Host data ready. No game was installed or built."
                        if self.action in ("prepare", "catalog") else "Completed.")
                self.status.set(done if item == 0 else "Stopped. See the error below.")
                for btn in self.buttons:
                    btn.configure(state="normal")
            else:
                self.log.insert("end", item)
                self.log.see("end")
        self.root.after(100, self.update)

    def close(self):
        if self.process:
            messagebox.showinfo("Working", "Please wait for the current step to finish.")
        else:
            self.root.destroy()


if __name__ == "__main__":
    import updates
    updates.start(build, Path(__file__).name, sys.argv)
    window = tk.Tk()
    if "--smoke" in sys.argv:
        window.withdraw()
    app = Builder(window)
    if "--smoke" in sys.argv:
        for name in SYSTEMS:
            app.platform.set(name)
            app.hint()
        window.after(150, window.destroy)
    window.mainloop()
