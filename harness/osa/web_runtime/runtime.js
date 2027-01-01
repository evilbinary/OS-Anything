/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * Browser / Node runtime for wasm-bundle output.  The whole system (reused
 * kernel-posix/process/posix + low-level *-wasm components + musl user apps)
 * is one WebAssembly module.  This file only instantiates it and provides
 * the low-level host imports used by the wasm drivers (serial-wasm,
 * net-wasm, timer-wasm, cpu-wasm).  Boot/startup/banner logic and the boot
 * script all live inside repository components / the embedded OAFS2 image.
 */

(function (global) {
  "use strict";

  var textDecoder = typeof TextDecoder !== "undefined" ? new TextDecoder("utf-8") : null;
  var textEncoder = typeof TextEncoder !== "undefined" ? new TextEncoder() : null;

  function nowMs() {
    if (typeof performance !== "undefined" && typeof performance.now === "function") {
      return performance.now();
    }
    return Date.now();
  }

  function interpretCode(code) {
    if (code === 3) return { ok: true, waiting: true, stopped: false };
    if (code === 2) return { ok: true, waiting: false, stopped: true };
    if (code === 0) return { ok: true, waiting: false, stopped: true };
    return { ok: false, waiting: false, stopped: true };
  }

  function createSession(config, opts) {
    opts = opts || {};
    config = config || {};
    var emit = function (text) {
      if (text && typeof opts.onOutput === "function") opts.onOutput(text);
    };
    var readFile = opts.readFile;
    if (typeof readFile !== "function") {
      throw new Error("createSession requires opts.readFile");
    }
    var inputLines = Array.isArray(opts.inputLines) ? opts.inputLines.slice() : [];
    var injectedLines = [];
    var pendingInput = new Uint8Array(0);
    var decoder = textDecoder || new TextDecoder("utf-8");
    var encoder = textEncoder || new TextEncoder();
    var instance = null;
    var started = false;
    var waiting = false;

    function nextInputLine() {
      if (injectedLines.length > 0) return injectedLines.shift();
      if (inputLines.length > 0) return inputLines.shift();
      if (typeof opts.pullInput === "function") {
        var line = opts.pullInput();
        if (typeof line === "string") return line;
      }
      return null;
    }

    var imports = {
      oa: {
        console_write: function (fd, ptr, len) {
          if (!instance || !len) return 0;
          var mem = new Uint8Array(instance.exports.memory.buffer, ptr, len);
          var text = decoder.decode(mem, { stream: true });
          if (text) emit(text);
          return len;
        },
        console_read: function (ptr, len) {
          if (!instance || !len) return 0;
          if (pendingInput.length === 0) {
            var line = nextInputLine();
            if (line === null) return 0;
            pendingInput = encoder.encode(line + "\n");
          }
          var n = Math.min(len, pendingInput.length);
          new Uint8Array(instance.exports.memory.buffer, ptr, n).set(pendingInput.subarray(0, n));
          pendingInput = pendingInput.slice(n);
          return n;
        },
        console_has_input: function () {
          return pendingInput.length > 0 || inputLines.length > 0 ? 1 : 0;
        },
        desktop_launch: function (ptr, len) {
          if (!instance || !ptr || !len || typeof opts.onLaunchApp !== "function") return 0;
          try {
            var memory = instance.exports.memory.buffer;
            if (ptr < 0 || len < 0 || ptr + len > memory.byteLength) return 0;
            var id = decoder.decode(new Uint8Array(memory, ptr, len));
            return opts.onLaunchApp(id) ? 1 : 0;
          } catch (err) {
            return 0;
          }
        },
        display_present: function (ptr, width, height, pitch) {
          if (!instance || !ptr || !width || !height || !pitch) return 0;
          if (typeof opts.onDisplay !== "function") return 0;
          var memory = instance.exports.memory.buffer;
          var need = pitch * (height - 1) + width * 4;
          if (ptr < 0 || need < 0 || ptr + need > memory.byteLength) return -22;
          var src = new Uint8Array(memory, ptr, need);
          var pixels = new Uint8ClampedArray(width * height * 4);
          for (var y = 0; y < height; y++) {
            var row = y * pitch;
            for (var x = 0; x < width; x++) {
              var si = row + x * 4;
              var di = (y * width + x) * 4;
              pixels[di] = src[si + 2];
              pixels[di + 1] = src[si + 1];
              pixels[di + 2] = src[si];
              pixels[di + 3] = src[si + 3] || 255;
            }
          }
          opts.onDisplay({ width: width, height: height, pixels: pixels });
          return 0;
        },
        clock_ms: function () {
          return BigInt(Math.floor(nowMs()));
        },
        clock_ns: function () {
          return BigInt(Math.floor(nowMs() * 1000000));
        },
        net_open: function () { return -95; },
        net_close: function () { return -95; },
        net_mac: function () { return -95; },
        net_link: function () { return -95; },
        net_info: function () { return -95; },
        net_read: function () { return -95; },
        net_write: function () { return -95; },
        net_stats: function () { return -95; }
      }
    };

    async function runBoot() {
      if (started) {
        return { ok: true, code: 0, waiting: waiting, stopped: !waiting, commands: [] };
      }
      started = true;
      var wasmRel = config.wasm || "os.wasm";
      try {
        var bytes = await readFile(wasmRel);
        var result = await WebAssembly.instantiate(bytes, imports);
        instance = result.instance;
        if (instance.exports && instance.exports.__stack_pointer) {
          var sp = instance.exports.__stack_pointer;
          if (typeof config.stack_top === "number" && sp && "value" in sp) {
            sp.value = config.stack_top >>> 0;
          }
        }
        if (!instance.exports || typeof instance.exports.oa_wasm_main !== "function") {
          throw new Error("missing oa_wasm_main export");
        }
        var code = instance.exports.oa_wasm_main();
        var state = interpretCode(code);
        waiting = state.waiting;
        var tail = decoder.decode();
        if (tail) emit(tail);
        return { ok: state.ok, code: code, waiting: waiting, stopped: state.stopped, commands: [] };
      } catch (err) {
        emit("\n[web-runtime] " + (err && err.message ? err.message : String(err)) + "\n");
        var tailErr = decoder.decode();
        if (tailErr) emit(tailErr);
        return { ok: false, code: 1, waiting: false, stopped: true, commands: [] };
      }
    }

    function sendLine(line) {
      if (!instance) {
        return { ok: false, code: 1, waiting: false, stopped: true, error: "not booted" };
      }
      if (!waiting) {
        return { ok: false, code: 1, waiting: false, stopped: true, error: "not waiting for input" };
      }
      injectedLines.push(String(line === undefined || line === null ? "" : line));
      waiting = false;
      try {
        if (typeof instance.exports.oa_wasm_resume_input !== "function") {
          throw new Error("missing oa_wasm_resume_input export");
        }
        var code = instance.exports.oa_wasm_resume_input();
        var state = interpretCode(code);
        waiting = state.waiting;
        var tail = decoder.decode();
        if (tail) emit(tail);
        return { ok: state.ok, code: code, waiting: waiting, stopped: state.stopped };
      } catch (err) {
        emit("\n[web-runtime] " + (err && err.message ? err.message : String(err)) + "\n");
        return { ok: false, code: 1, waiting: false, stopped: true };
      }
    }

    function sendPointer(kind, x, y, pressed) {
      if (!instance || typeof instance.exports.oa_wasm_pointer_event !== "function") {
        return { ok: false, waiting: waiting, stopped: !waiting };
      }
      try {
        var code = instance.exports.oa_wasm_pointer_event(
          kind | 0, x | 0, y | 0, pressed ? 1 : 0
        );
        var tail = decoder.decode();
        if (tail) emit(tail);
        if (code === 2 || code === 0) {
          waiting = false;
        }
        return { ok: true, code: code, waiting: waiting, stopped: !waiting };
      } catch (err) {
        emit("\n[web-runtime] " + (err && err.message ? err.message : String(err)) + "\n");
        return { ok: false, waiting: waiting, stopped: !waiting };
      }
    }

    return {
      runBoot: runBoot,
      sendLine: sendLine,
      sendPointer: sendPointer,
      isStopped: function () { return started; },
      isWaiting: function () { return waiting; }
    };
  }

  async function runBundle(config, opts) {
    var output = "";
    var combined = Object.assign({}, opts || {}, {
      onOutput: function (text) {
        output += text;
        if (opts && typeof opts.onOutput === "function") opts.onOutput(text);
      }
    });
    var session = createSession(config, combined);
    var res = await session.runBoot();
    res.output = output;
    res.missing = (config.expect || []).filter(function (item) {
      return output.indexOf(item) === -1;
    });
    return res;
  }

  var API = {
    createSession: createSession,
    runBundle: runBundle
  };
  global.OsaWasmRuntime = API;
  if (typeof module !== "undefined" && module.exports) {
    module.exports = API;
  }
})(typeof globalThis !== "undefined" ? globalThis : this);
