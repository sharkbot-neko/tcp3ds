"""Tkinter GUI for sending Action Replay codes to TCP3DS."""
from __future__ import annotations

import queue
import threading
import tkinter as tk
from tkinter import ttk
from typing import Callable

from tcp3ds import TCP3DS


class TCP3DSGui:
    def __init__(self, root: tk.Tk):
        self.root = root
        self.root.title("TCP3DS AR Sender")
        self.root.geometry("760x650")
        self.root.minsize(620, 500)

        self.results: queue.Queue[tuple[str, object]] = queue.Queue()
        self.busy = False
        self.host_var = tk.StringVar()
        self.port_var = tk.StringVar(value="4950")
        self.title_id_var = tk.StringVar()
        self.status_var = tk.StringVar(value="3DSのIPアドレスを入力してください。")

        self._build_ui()
        self.root.after(50, self._poll_results)

    def _build_ui(self) -> None:
        self.root.columnconfigure(0, weight=1)
        self.root.rowconfigure(2, weight=3)
        self.root.rowconfigure(4, weight=1)

        connection = ttk.LabelFrame(self.root, text="接続")
        connection.grid(row=0, column=0, sticky="ew", padx=10, pady=(10, 6))
        connection.columnconfigure(1, weight=1)

        ttk.Label(connection, text="3DS IP:").grid(row=0, column=0, padx=(8, 4), pady=8, sticky="w")
        self.host_entry = ttk.Entry(connection, textvariable=self.host_var)
        self.host_entry.grid(row=0, column=1, padx=4, pady=8, sticky="ew")
        ttk.Label(connection, text="ポート:").grid(row=0, column=2, padx=(12, 4), pady=8, sticky="e")
        self.port_entry = ttk.Entry(connection, textvariable=self.port_var, width=7)
        self.port_entry.grid(row=0, column=3, padx=(4, 8), pady=8, sticky="w")

        target = ttk.LabelFrame(self.root, text="対象タイトル")
        target.grid(row=1, column=0, sticky="new", padx=10, pady=6)
        target.columnconfigure(1, weight=1)
        ttk.Label(target, text="タイトルID:").grid(row=0, column=0, padx=(8, 4), pady=8, sticky="w")
        self.title_entry = ttk.Entry(target, textvariable=self.title_id_var)
        self.title_entry.grid(row=0, column=1, padx=4, pady=8, sticky="ew")
        self.current_button = ttk.Button(target, text="現在のタイトルID取得", command=self.get_current_title)
        self.current_button.grid(row=0, column=2, padx=4, pady=8)
        self.list_button = ttk.Button(target, text="実行中プロセス一覧", command=self.list_titles)
        self.list_button.grid(row=0, column=3, padx=(4, 8), pady=8)

        codes_frame = ttk.LabelFrame(self.root, text="CTRPF形式ARコード")
        codes_frame.grid(row=2, column=0, sticky="nsew", padx=10, pady=6)
        codes_frame.columnconfigure(0, weight=1)
        codes_frame.rowconfigure(0, weight=1)
        self.code_text = tk.Text(codes_frame, height=12, wrap="none", undo=True)
        self.code_text.grid(row=0, column=0, sticky="nsew", padx=(8, 0), pady=8)
        yscroll = ttk.Scrollbar(codes_frame, orient="vertical", command=self.code_text.yview)
        yscroll.grid(row=0, column=1, sticky="ns", padx=(0, 8), pady=8)
        xscroll = ttk.Scrollbar(codes_frame, orient="horizontal", command=self.code_text.xview)
        xscroll.grid(row=1, column=0, sticky="ew", padx=(8, 0), pady=(0, 8))
        self.code_text.configure(yscrollcommand=yscroll.set, xscrollcommand=xscroll.set)

        actions = ttk.Frame(self.root)
        actions.grid(row=3, column=0, sticky="new", padx=10, pady=(0, 6))
        actions.columnconfigure(0, weight=1)
        ttk.Label(actions, textvariable=self.status_var).grid(row=0, column=0, sticky="w")
        self.send_button = ttk.Button(actions, text="ARコードを送信・実行", command=self.send_codes)
        self.send_button.grid(row=0, column=1, padx=(8, 4))
        self.clear_button = ttk.Button(actions, text="ログ消去", command=self.clear_log)
        self.clear_button.grid(row=0, column=2, padx=(4, 0))

        output_frame = ttk.LabelFrame(self.root, text="応答")
        output_frame.grid(row=4, column=0, sticky="nsew", padx=10, pady=(0, 10))
        output_frame.columnconfigure(0, weight=1)
        output_frame.rowconfigure(0, weight=1)
        self.output = tk.Text(output_frame, height=7, wrap="word", state="disabled")
        self.output.grid(row=0, column=0, sticky="nsew", padx=(8, 0), pady=8)
        output_scroll = ttk.Scrollbar(output_frame, orient="vertical", command=self.output.yview)
        output_scroll.grid(row=0, column=1, sticky="ns", padx=(0, 8), pady=8)
        self.output.configure(yscrollcommand=output_scroll.set)

        ttk.Label(
            self.root,
            text="FDフックとF0 ASMは未対応です。コードは受信時に一度だけ実行します。",
        ).grid(row=5, column=0, padx=12, pady=(0, 8), sticky="w")

    def _connection(self) -> tuple[str, int]:
        host = self.host_var.get().strip()
        if not host:
            raise ValueError("3DSのIPアドレスを入力してください。")
        try:
            port = int(self.port_var.get())
        except ValueError as exc:
            raise ValueError("ポートは1〜65535の数値で入力してください。") from exc
        if not 1 <= port <= 65535:
            raise ValueError("ポートは1〜65535の数値で入力してください。")
        return host, port

    def _start_request(self, operation: str, action: Callable[[TCP3DS], object]) -> None:
        if self.busy:
            return
        try:
            host, port = self._connection()
        except ValueError as exc:
            self.status_var.set(str(exc))
            return

        self.busy = True
        self._set_buttons_enabled(False)
        self.status_var.set("3DSへ接続中…")

        def worker() -> None:
            try:
                with TCP3DS(host, port, timeout=8.0) as client:
                    result = action(client)
                self.results.put((operation, result))
            except Exception as exc:  # surfaced in the GUI response pane
                self.results.put((operation, exc))

        threading.Thread(target=worker, daemon=True).start()

    def get_current_title(self) -> None:
        self._start_request("current", lambda client: client.current_title_id())

    def list_titles(self) -> None:
        self._start_request("list", lambda client: client.running_titles())

    def send_codes(self) -> None:
        title_id = self.title_id_var.get().strip()
        code_text = self.code_text.get("1.0", "end-1c").strip()
        if len(title_id) != 16 or any(c not in "0123456789abcdefABCDEF" for c in title_id):
            self.status_var.set("タイトルIDは16桁の16進数で入力してください。")
            return
        if not code_text:
            self.status_var.set("送信するARコードを入力してください。")
            return
        self._start_request("execute", lambda client: client.ar_execute(title_id, code_text))

    def _poll_results(self) -> None:
        try:
            while True:
                operation, result = self.results.get_nowait()
                self.busy = False
                self._set_buttons_enabled(True)
                if isinstance(result, Exception):
                    self.status_var.set("通信またはコマンドでエラーが発生しました。")
                    self._append_output(f"[{operation}] ERROR: {result}")
                elif operation == "current":
                    self.title_id_var.set(str(result))
                    self.status_var.set(f"タイトルIDを取得しました: {result}")
                    self._append_output(f"[title.current] {result}")
                elif operation == "list":
                    self.status_var.set("実行中プロセス一覧を取得しました。")
                    self._append_output(f"[title.list]\n{result}")
                else:
                    self.status_var.set(f"ARコードを実行しました: {result}")
                    self._append_output(f"[ar.exec] {result}")
        except queue.Empty:
            pass
        self.root.after(50, self._poll_results)

    def _set_buttons_enabled(self, enabled: bool) -> None:
        state = "normal" if enabled else "disabled"
        self.current_button.configure(state=state)
        self.list_button.configure(state=state)
        self.send_button.configure(state=state)

    def _append_output(self, text: str) -> None:
        self.output.configure(state="normal")
        self.output.insert("end", text + "\n\n")
        self.output.see("end")
        self.output.configure(state="disabled")

    def clear_log(self) -> None:
        self.output.configure(state="normal")
        self.output.delete("1.0", "end")
        self.output.configure(state="disabled")


def main() -> None:
    root = tk.Tk()
    TCP3DSGui(root)
    root.mainloop()


if __name__ == "__main__":
    main()
