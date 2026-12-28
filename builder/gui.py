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

HERE = Path(__file__).resolve().parent
SYSTEMS = {"Nintendo Switch": "switch", "PS Vita": "vita", "New Nintendo 3DS": "3ds"}
LOCAL = (HERE / "platform.txt").read_text("ascii").strip()
LABEL = next(label for label, value in SYSTEMS.items() if value == LOCAL)


class Builder:
    def __init__(self, root):
        self.root = root
        root.title("Underground | Local builder 50")
        root.minsize(780, 570)
        frame = ttk.Frame(root, padding=18)
        frame.pack(fill="both", expand=True)
        frame.columnconfigure(1, weight=1)
        frame.rowconfigure(10, weight=1)
        self.messages = queue.Queue()
        self.process = False
        self.buttons = []
        self.fields = {}
        self.paths = {}
        self.platform = tk.StringVar(value=LABEL)
        ttk.Label(frame, text="Build a console copy", font=("Segoe UI", 17, "bold")).grid(
            row=0, column=0, columnspan=4, sticky="w", pady=(0, 10))
        ttk.Label(frame, text="Platform").grid(row=1, column=0, sticky="w")
        menu = ttk.Combobox(frame, values=list(SYSTEMS), state="readonly", textvariable=self.platform)
        menu.grid(row=1, column=1, sticky="ew")
        menu.bind("<<ComboboxSelected>>", self.hint)
        self.how = ttk.Label(frame, wraplength=740)
        self.how.grid(row=2, column=0, columnspan=4, sticky="w", pady=(7, 14))
        for row, key, label, folder, file in (
            (3, "pc", "Underground 1.4 USA", True, False),
            (4, "mw", "Most Wanted PC", True, True),
            (5, "output", "Output parent", True, False),
            (6, "binary", "Local build (optional)", False, True),
        ):
            self.fields[key] = tk.StringVar()
            ttk.Label(frame, text=label).grid(row=row, column=0, sticky="w", padx=(0, 10))
            ttk.Entry(frame, textvariable=self.fields[key], width=54).grid(
                row=row, column=1, sticky="ew", pady=4)
            if folder:
                ttk.Button(frame, text="Folder...", command=lambda k=key: self.pick(k, True)).grid(
                    row=row, column=2, padx=(5, 0))
            if file:
                ttk.Button(frame, text="Image / ZIP..." if key == "mw" else "File...",
                           command=lambda k=key: self.pick(k, False)).grid(row=row, column=3, padx=5)
        self.hint()
        actions = ttk.Frame(frame)
        actions.grid(row=7, column=0, columnspan=4, sticky="ew", pady=(14, 8))
        for title, action in (("Check inputs", "check"), ("Build", "build"),
                              ("SDK folders", "paths"), ("Python packages", "deps"), ("Instructions", "help")):
            button = ttk.Button(actions, text=title, command=lambda a=action: self.start(a))
            button.pack(side="left", padx=(0, 8))
            self.buttons.append(button)
        self.status = tk.StringVar(value="Ready. Use your own PC files. Game files stay on this PC.")
        ttk.Label(frame, textvariable=self.status).grid(row=8, column=0, columnspan=4, sticky="w")
        self.bar = ttk.Progressbar(frame, mode="indeterminate")
        self.bar.grid(row=9, column=0, columnspan=4, sticky="ew", pady=8)
        self.log = ScrolledText(frame, height=12, width=80, font=("Consolas", 9), wrap="word")
        self.log.grid(row=10, column=0, columnspan=4, sticky="nsew")
        root.after(100, self.update)
        root.protocol("WM_DELETE_WINDOW", self.close)

    def hint(self, event=None):
        tag = SYSTEMS[self.platform.get()]
        where = "Local source." if tag == LOCAL else "Other target: Git will download source from Horraizer on GitHub."
        self.how.configure(text=where + " " + {
            "switch": "Requires devkitPro Switch or the gameplay NRO.",
            "vita": "Requires VitaSDK and your GXP cache or the gameplay VPK.",
            "3ds": "New 3DS only. Requires host converters and devkitARM. See Instructions.",
        }[tag])
        if event is not None:
            self.fields["binary"].set("")

    def pick(self, name, folder):
        if folder:
            value = filedialog.askdirectory(mustexist=True)
        else:
            ext = {"vita": "*.vpk", "switch": "*.nro", "3ds": "*.3dsx"}[SYSTEMS[self.platform.get()]]
            value = filedialog.askopenfilename(filetypes=[("Local file", "*.zip *.iso *.7z" if name == "mw" else ext)])
        if value:
            self.fields[name].set(value)

    def setup(self):
        target = SYSTEMS[self.platform.get()]
        fields = {
            "switch": [("NFSU_MSYS", "devkitPro MSYS2 root")],
            "vita": [("VITASDK", "VitaSDK"), ("DRIVE_GXP", "Vita shader cache"),
                     ("DRIVE_VITA2D_SOURCE", "Local libvita2d source (optional)")],
            "3ds": [("DEVKITPRO", "devkitPro root with devkitARM"),
                    ("UG_HOST_BIN", "MinGW bin directory"), ("UG_FFMPEG", "FFmpeg bin directory")],
        }[target]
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
            if not messagebox.askyesno("Python packages", "Install packages from builder/requirements.txt with pip?"):
                return
            args = ["-m", "pip", "install", "-r", str(HERE / "requirements.txt")]
        else:
            for field in ("pc", "mw") if action == "check" else ("pc", "mw", "output"):
                if not items[field]:
                    messagebox.showerror("Missing input", "Choose a location for " + field)
                    return
            args = [str(HERE / "build.py"), "--target", tag, "--pc", items["pc"], "--mw", items["mw"]]
            if action == "check":
                args.append("--check")
            else:
                folder = Path(items["output"]) / ("UG-" + tag + "-50")
                index = 1
                while folder.exists():
                    index += 1
                    folder = folder.with_name(f"UG-{tag}-50-{index}")
                args.extend(["--output", str(folder)])
                if items["binary"]:
                    args.extend(["--binary", items["binary"]])
        self.log.delete("1.0", "end")
        self.process = True
        self.status.set("Working. You can follow progress below.")
        self.bar.start()
        for btn in self.buttons:
            btn.configure(state="disabled")
        env = dict(os.environ, PYTHONIOENCODING="utf-8")
        for key, value in self.paths.items():
            if not value:
                continue
            if key in ("UG_HOST_BIN", "UG_FFMPEG"):
                if tag == "3ds":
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
                self.status.set("Completed." if item == 0 else "Stopped. See the error below.")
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
