#!/usr/bin/env python3
"""Interactive Tkinter PC Simulator (240x320, scalable 1x/2x/3x) for UNIWA V2000 / MOCOR 20A."""

from __future__ import annotations

import argparse
import sys
import tkinter as tk
from pathlib import Path
from tkinter import filedialog, ttk

from PIL import Image, ImageTk

ROOT = Path(r"C:\V2000\99_NO_FLASHEAR_DESARROLLO\v2000_sms_v2")
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from emulator.mocor_emu import LCD_H, LCD_W, MocorEmu, WIN_NAMES, load_registered_apps
from emulator.symbols import MocorFault


class MocorSimGui:
    """Interactive 240x320 Nokia S30+ / MOCOR 20A simulator window."""

    def __init__(self, root: tk.Tk, scale: int = 2, empty: bool = False, initial_app: str = "sms") -> None:
        self.root = root
        self.scale = scale if scale in (1, 2, 3) else 2
        self.empty = empty
        self.initial_app = initial_app
        self.reg_apps = load_registered_apps()
        self._photo: ImageTk.PhotoImage | None = None
        self._last_flush = -1
        self._timer_running = False

        self.root.title("UNIWA V2000 / MOCOR 20A Simulator (240x320)")
        self.root.configure(bg="#12161C")
        self.root.resizable(False, False)

        self.emu = self._create_emu()
        self._build_ui()
        self._bind_keys()
        self._refresh_screen(force=True)
        self._log("Simulador MOCOR semi-nativo listo. Clic en LCD para foco de teclado.")

    def _create_emu(self) -> MocorEmu:
        emu = MocorEmu(auto_deliver_sent=True)
        emu.boot_cold()
        if not self.empty:
            emu.seed_demo_data()
        if self.initial_app and self.initial_app != "sms":
            emu.open_app(self.initial_app)
        else:
            emu.open_sms_app()
        return emu

    def _build_ui(self) -> None:
        outer = tk.Frame(self.root, bg="#12161C", padx=10, pady=10)
        outer.pack(fill=tk.BOTH, expand=True)

        # ---- Left Column: LCD + Keypad ----
        left = tk.Frame(outer, bg="#12161C")
        left.pack(side=tk.LEFT, anchor=tk.N)

        bar = tk.Frame(left, bg="#12161C")
        bar.pack(fill=tk.X, pady=(0, 6))
        tk.Label(bar, text="LCD 240x320 RGB565", fg="#E6ECF5", bg="#12161C", font=("Segoe UI", 10, "bold")).pack(
            side=tk.LEFT
        )
        self.scale_btn = tk.Button(
            bar,
            text=f"Escala: {self.scale}x",
            command=self._toggle_scale,
            bg="#1F2937",
            fg="#FFFFFF",
            relief=tk.FLAT,
            padx=8,
        )
        self.scale_btn.pack(side=tk.RIGHT)

        self.lcd_label = tk.Label(left, bg="#000000", bd=2, relief=tk.SOLID, cursor="hand2")
        self.lcd_label.pack()
        self.lcd_label.bind("<Button-1>", lambda _e: self.lcd_label.focus_set())

        # Physical Nokia keypad grid
        kpad = tk.Frame(left, bg="#181E27", padx=8, pady=8, bd=1, relief=tk.SOLID)
        kpad.pack(fill=tk.X, pady=(8, 0))

        nav_rows = [
            [("LSK (F1)", "ok", "#0075F6"), ("↑", "up", "#283241"), ("RSK (F2)", "cancel", "#374151")],
            [("←", "left", "#283241"), ("OK (Enter)", "web", "#0075F6"), ("→", "right", "#283241")],
            [("Llamar (F3)", "green", "#15803D"), ("↓", "down", "#283241"), ("Rojo (F4)", "red", "#B91C1C")],
        ]
        for r_i, row in enumerate(nav_rows):
            for c_i, (lbl, kname, col) in enumerate(row):
                b = tk.Button(
                    kpad,
                    text=lbl,
                    width=10,
                    bg=col,
                    fg="#FFFFFF",
                    activebackground="#3B82F6",
                    activeforeground="#FFFFFF",
                    relief=tk.FLAT,
                    font=("Segoe UI", 8, "bold"),
                    command=lambda k=kname: self._on_key(k),
                )
                b.grid(row=r_i, column=c_i, padx=2, pady=2, sticky="ew")

        num_rows = [
            [("1 .,", "1"), ("2 abc", "2"), ("3 def", "3")],
            [("4 ghi", "4"), ("5 jkl", "5"), ("6 mno", "6")],
            [("7 pqrs", "7"), ("8 tuv", "8"), ("9 wxyz", "9")],
            [("* +", "star"), ("0 _", "0"), ("# Modo", "hash")],
        ]
        for r_i, row in enumerate(num_rows, start=3):
            for c_i, (lbl, kname) in enumerate(row):
                b = tk.Button(
                    kpad,
                    text=lbl,
                    width=10,
                    bg="#232B38",
                    fg="#E5E7EB",
                    activebackground="#374151",
                    activeforeground="#FFFFFF",
                    relief=tk.FLAT,
                    font=("Segoe UI", 9),
                    command=lambda k=kname: self._on_key(k),
                )
                b.grid(row=r_i, column=c_i, padx=2, pady=2, sticky="ew")

        # ---- Right Column: Telemetry, SIMs, Incoming SMS, Log ----
        right = tk.Frame(outer, bg="#12161C", padx=12)
        right.pack(side=tk.LEFT, fill=tk.BOTH, expand=True, anchor=tk.N)

        # Telemetry box
        tel_box = tk.LabelFrame(right, text=" Estado & Telemetría ", bg="#181E27", fg="#93C5FD", padx=8, pady=6)
        tel_box.pack(fill=tk.X, pady=(0, 8))
        self.tel_var = tk.StringVar(value="")
        tk.Label(
            tel_box,
            textvariable=self.tel_var,
            justify=tk.LEFT,
            anchor=tk.W,
            bg="#181E27",
            fg="#E5E7EB",
            font=("Consolas", 9),
        ).pack(fill=tk.X)

        # SIM 1 / 2 box
        sim_box = tk.LabelFrame(right, text=" Estado SIM 1 / SIM 2 & Red ", bg="#181E27", fg="#93C5FD", padx=8, pady=6)
        sim_box.pack(fill=tk.X, pady=(0, 8))

        self.sim1_var = tk.BooleanVar(value=self.emu.sim_ok[0])
        self.sim2_var = tk.BooleanVar(value=self.emu.sim_ok[1])
        self.auto_send_var = tk.BooleanVar(value=self.emu.auto_deliver_sent)

        sim_row = tk.Frame(sim_box, bg="#181E27")
        sim_row.pack(fill=tk.X)
        tk.Checkbutton(
            sim_row,
            text="SIM 1 Activa",
            variable=self.sim1_var,
            command=self._on_sim_change,
            bg="#181E27",
            fg="#E5E7EB",
            selectcolor="#0F172A",
            activebackground="#181E27",
        ).pack(side=tk.LEFT, padx=(0, 10))
        tk.Checkbutton(
            sim_row,
            text="SIM 2 Activa",
            variable=self.sim2_var,
            command=self._on_sim_change,
            bg="#181E27",
            fg="#E5E7EB",
            selectcolor="#0F172A",
            activebackground="#181E27",
        ).pack(side=tk.LEFT)

        sim_row2 = tk.Frame(sim_box, bg="#181E27")
        sim_row2.pack(fill=tk.X, pady=(4, 0))
        tk.Checkbutton(
            sim_row2,
            text="Auto-confirmar SMS enviado",
            variable=self.auto_send_var,
            command=self._on_auto_send_toggle,
            bg="#181E27",
            fg="#CBD5E1",
            selectcolor="#0F172A",
            activebackground="#181E27",
        ).pack(side=tk.LEFT)
        tk.Button(
            sim_row2,
            text="Simular Fallo Envío",
            command=self._simulate_send_fail,
            bg="#7F1D1D",
            fg="#FFFFFF",
            relief=tk.FLAT,
            padx=8,
        ).pack(side=tk.RIGHT)

        # Incoming SMS Simulator
        sms_box = tk.LabelFrame(right, text=" Simular SMS Entrante ", bg="#181E27", fg="#93C5FD", padx=8, pady=6)
        sms_box.pack(fill=tk.X, pady=(0, 8))

        tk.Label(sms_box, text="Remitente:", bg="#181E27", fg="#CBD5E1").grid(row=0, column=0, sticky=tk.W, pady=2)
        self.sender_entry = tk.Entry(sms_box, width=26, bg="#0F172A", fg="#FFFFFF", insertbackground="#FFFFFF")
        self.sender_entry.insert(0, "+5491155551234")
        self.sender_entry.grid(row=0, column=1, padx=4, pady=2, sticky="ew")

        tk.Label(sms_box, text="Mensaje:", bg="#181E27", fg="#CBD5E1").grid(row=1, column=0, sticky=tk.W, pady=2)
        self.msg_entry = tk.Entry(sms_box, width=26, bg="#0F172A", fg="#FFFFFF", insertbackground="#FFFFFF")
        self.msg_entry.insert(0, "Hola! Probando SMS entrante")
        self.msg_entry.grid(row=1, column=1, padx=4, pady=2, sticky="ew")

        self.in_sim_var = tk.IntVar(value=0)
        sim_pick = tk.Frame(sms_box, bg="#181E27")
        sim_pick.grid(row=2, column=0, columnspan=2, sticky="ew", pady=(4, 2))
        tk.Radiobutton(
            sim_pick, text="SIM 1", variable=self.in_sim_var, value=0, bg="#181E27", fg="#E5E7EB", selectcolor="#0F172A"
        ).pack(side=tk.LEFT)
        tk.Radiobutton(
            sim_pick, text="SIM 2", variable=self.in_sim_var, value=1, bg="#181E27", fg="#E5E7EB", selectcolor="#0F172A"
        ).pack(side=tk.LEFT, padx=(6, 12))
        tk.Button(
            sim_pick,
            text="Recibir SMS",
            command=self._on_inject_sms,
            bg="#0075F6",
            fg="#FFFFFF",
            relief=tk.FLAT,
            padx=10,
        ).pack(side=tk.LEFT, padx=(0, 6))
        self.alert_btn = tk.Button(
            sim_pick,
            text="Leer Alerta",
            command=self._on_alert_read,
            bg="#334155",
            fg="#FFFFFF",
            relief=tk.FLAT,
            padx=8,
        )
        self.alert_btn.pack(side=tk.LEFT)
        sms_box.columnconfigure(1, weight=1)

        # Quick actions
        act = tk.Frame(right, bg="#12161C")
        act.pack(fill=tk.X, pady=(0, 8))
        btns = [
            ("Mensajes", self._act_open_list),
            ("Nuevo SMS", self._act_open_compose),
            ("Ajustes", self._act_open_settings),
        ]
        for app in self.reg_apps:
            app_name = app["name"]
            lbl = app.get("title", app_name)[:12]
            btns.append((lbl, lambda n=app_name: self._act_open_reg_app(n)))
        btns.extend([("Guardar PNG", self._act_save_png), ("Reiniciar", self._act_reset)])
        for txt, fn in btns:
            tk.Button(
                act, text=txt, command=fn, bg="#1F2937", fg="#E5E7EB", relief=tk.FLAT, padx=7, pady=3
            ).pack(side=tk.LEFT, padx=(0, 4))

        # Event / Fault Log
        log_box = tk.LabelFrame(right, text=" Log de Eventos & Trazas ", bg="#181E27", fg="#93C5FD", padx=6, pady=6)
        log_box.pack(fill=tk.BOTH, expand=True)
        self.log_text = tk.Text(
            log_box,
            width=52,
            height=16,
            bg="#0B0F14",
            fg="#D1D5DB",
            font=("Consolas", 8),
            state=tk.DISABLED,
            wrap=tk.WORD,
        )
        sb = ttk.Scrollbar(log_box, command=self.log_text.yview)
        self.log_text.configure(yscrollcommand=sb.set)
        self.log_text.pack(side=tk.LEFT, fill=tk.BOTH, expand=True)
        sb.pack(side=tk.RIGHT, fill=tk.Y)

    def _bind_keys(self) -> None:
        self.root.bind("<KeyPress>", self._on_physical_key)

    def _on_physical_key(self, event: tk.Event) -> None:
        focused = self.root.focus_get()
        if isinstance(focused, (tk.Entry, ttk.Entry)):
            return
        ks = event.keysym
        shift = bool(event.state & 0x1)
        mapping = {
            "Up": "up",
            "Down": "down",
            "Left": "left",
            "Right": "right",
            "Return": "web",
            "KP_Enter": "web",
            "F1": "ok",
            "q": "ok",
            "Q": "ok",
            "F2": "cancel",
            "Escape": "cancel",
            "BackSpace": "long_cancel" if shift else "cancel",
            "F3": "green",
            "F4": "red",
            "End": "red",
            "asterisk": "star",
            "KP_Multiply": "star",
            "numbersign": "hash",
            "KP_Divide": "hash",
            "plus": "long_0",
            "KP_Add": "long_0",
        }
        if ks in mapping:
            self._on_key(mapping[ks])
            return
        if ks == "0" and shift:
            self._on_key("long_0")
            return
        if len(ks) == 1 and ks in "0123456789":
            self._on_key(ks)
            return
        if ks.startswith("KP_") and len(ks) == 4 and ks[3].isdigit():
            self._on_key(ks[3])

    def _run_safe(self, label: str, fn) -> None:
        try:
            fn()
        except MocorFault as exc:
            self._log(f"[FAULT] {label}: {exc.fault_type}\n{exc.report}")
        except Exception as exc:
            self._log(f"[ERROR] {label}: {type(exc).__name__}: {exc}")
        self._refresh_screen(force=True)

    def _on_key(self, key_name: str) -> None:
        self._run_safe(f"key({key_name})", lambda: self.emu.press_key(key_name))

    def _on_sim_change(self) -> None:
        self._run_safe("set_sim", lambda: self.emu.set_sim_state(self.sim1_var.get(), self.sim2_var.get()))
        self._log(f"SIM1={int(self.sim1_var.get())} SIM2={int(self.sim2_var.get())}")

    def _on_auto_send_toggle(self) -> None:
        self.emu.auto_deliver_sent = self.auto_send_var.get()

    def _simulate_send_fail(self) -> None:
        sim = 0 if self.sim1_var.get() else 1
        self._run_safe("send_fail", lambda: self.emu.call_thumb(self.emu.syms["sms_v2_on_send_cnf"], sim, 0))
        self._log(f"Simulado fallo de envío en SIM {sim + 1}")

    def _on_inject_sms(self) -> None:
        sender = self.sender_entry.get().strip() or "+5491155551234"
        body = self.msg_entry.get().strip() or "Hola!"
        sim = self.in_sim_var.get()
        prompted = [False]

        def _do():
            prompted[0] = self.emu.inject_incoming_sms(sender, body, sim=sim)

        self._run_safe("incoming_sms", _do)
        if prompted[0]:
            self.alert_btn.configure(bg="#D97706")
            self._log(f"SMS entrante de {sender} (SIM {sim + 1}) -> ShowNewMsgPrompt activo (clic 'Leer Alerta')")
        else:
            self._log(f"SMS entrante de {sender} (SIM {sim + 1}) -> refrescado en vivo en hilo")
        self.lcd_label.focus_set()

    def _on_alert_read(self) -> None:
        self.alert_btn.configure(bg="#334155")
        self._run_safe("alert_read", self.emu.trigger_alert_read)

    def _act_open_list(self) -> None:
        self._run_safe("open_sms", self.emu.open_sms_app)

    def _act_open_compose(self) -> None:
        self._run_safe("open_compose", self.emu.open_compose_app)

    def _act_open_settings(self) -> None:
        self._run_safe("open_settings", self.emu.open_settings_app)

    def _act_open_reg_app(self, app_name: str) -> None:
        self._run_safe(f"open_app({app_name})", lambda: self.emu.open_app(app_name))
        self.lcd_label.focus_set()

    def _act_save_png(self) -> None:
        p = filedialog.asksaveasfilename(
            defaultextension=".png",
            filetypes=[("PNG image", "*.png")],
            initialdir=str(ROOT / "out"),
            initialfile="sim_capture.png",
        )
        if p:
            self.emu.canvas.save(p)
            self._log(f"Captura guardada en {p}")

    def _act_reset(self) -> None:
        self.emu = self._create_emu()
        self.sim1_var.set(self.emu.sim_ok[0])
        self.sim2_var.set(self.emu.sim_ok[1])
        self.auto_send_var.set(self.emu.auto_deliver_sent)
        self.alert_btn.configure(bg="#334155")
        self._log("Emulador reiniciado en frío.")
        self._refresh_screen(force=True)

    def _toggle_scale(self) -> None:
        self.scale = 1 if self.scale >= 2 else 2
        self.scale_btn.configure(text=f"Escala: {self.scale}x")
        self._refresh_screen(force=True)

    def _refresh_screen(self, force: bool = False) -> None:
        if force or self.emu.lcd_flush_count != self._last_flush:
            self._last_flush = self.emu.lcd_flush_count
            im = self.emu.canvas
            if self.scale != 1:
                im = im.resize((LCD_W * self.scale, LCD_H * self.scale), Image.Resampling.NEAREST)
            self._photo = ImageTk.PhotoImage(im)
            self.lcd_label.configure(image=self._photo)

        wname = WIN_NAMES.get(self.emu.focus_win, f"0x{self.emu.focus_win:08x}")
        w = self.emu.open_wins.get(self.emu.focus_win, {})
        ah = w.get("atv_handle", 0)
        ctrl = self.emu.ctrls.get(ah) if ah else None
        im_mode = ctrl["mode"] if ctrl else "-"
        native_tot = sum(self.emu.native_calls.values())
        self.tel_var.set(
            f"Win: {wname} | EditMode: {im_mode}\n"
            f"Heap max: {self.emu.max_alloc:,} B | PeakStack: {self.emu.peak_stack_bytes} B\n"
            f"Flushes: {self.emu.lcd_flush_count} | Native Stock calls: {native_tot}"
        )

    def _log(self, msg: str) -> None:
        self.log_text.configure(state=tk.NORMAL)
        self.log_text.insert(tk.END, msg + "\n")
        self.log_text.see(tk.END)
        self.log_text.configure(state=tk.DISABLED)

    def start_timer_loop(self) -> None:
        if not self._timer_running:
            self._timer_running = True
            self.root.after(100, self._tick_loop)

    def _tick_loop(self) -> None:
        if not self._timer_running:
            return
        try:
            fired = self.emu.tick_timers(100)
            if fired:
                self._refresh_screen(force=True)
        except MocorFault as exc:
            self._log(f"[TIMER FAULT] {exc.fault_type}\n{exc.report}")
        self.root.after(100, self._tick_loop)

    def run_smoke_test(self) -> None:
        """Automated non-interactive smoke test for headless CI / Windows validation."""
        self._tick_loop()
        self._on_key("down")
        self._on_key("enter")
        self.sim2_var.set(False)
        self._on_sim_change()
        self._on_inject_sms()
        self._refresh_screen(force=True)
        assert self._photo is not None
        assert self._photo.width() == LCD_W * self.scale
        assert self._photo.height() == LCD_H * self.scale
        self._timer_running = False
        print(
            f"SIM_GUI SMOKE PASS: scale={self.scale}x ({self._photo.width()}x{self._photo.height()}), "
            f"flushes={self.emu.lcd_flush_count}, native_calls={sum(self.emu.native_calls.values())}"
        )


def main() -> int:
    ap = argparse.ArgumentParser(description="Interactive 240x320 MOCOR V2000 Tkinter simulator.")
    ap.add_argument("--scale", type=int, choices=[1, 2, 3], default=2)
    ap.add_argument("--empty", action="store_true")
    ap.add_argument("--app", type=str, default="sms", help="Initial app to open ('sms' or registered app name)")
    ap.add_argument("--smoke-test", action="store_true", help="Verify GUI creation, render, key & SMS flow and exit")
    args = ap.parse_args()

    root = tk.Tk()
    if args.smoke_test:
        root.withdraw()
    app = MocorSimGui(root, scale=args.scale, empty=args.empty, initial_app=args.app)
    if args.smoke_test:
        app.run_smoke_test()
        root.destroy()
        return 0
    app.start_timer_loop()
    root.mainloop()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
