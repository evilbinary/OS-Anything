var TermState = {
  lines: [],
  count: 0,
  last: "—"
};

function termTrim(s) {
  if (!s) return "";
  var a = 0;
  var b = s.length;
  while (a < b && (s.charAt(a) === " " || s.charAt(a) === "\t")) a++;
  while (b > a && (s.charAt(b - 1) === " " || s.charAt(b - 1) === "\t")) b--;
  return s.substring(a, b);
}

function termLoad() {
  TermState.lines = [
    "YUI Shell Terminal 0.1.0",
    "EL0 microkernel · aarch64 · mquickjs JS",
    "Type a command or use the quick chips below.",
    ""
  ];
  YUI.log("[terminal] onLoad");
  termRender();
}

function termRender() {
  var out = TermState.lines.join("\n");
  YUI.setText("term_output", out);
  YUI.setText("term_side_cmd", "Last  ·  " + TermState.last);
  YUI.setText("term_side_count", "Commands  ·  " + TermState.count);
}

function termPush(line) {
  TermState.lines.push(line);
  while (TermState.lines.length > 18) {
    TermState.lines.shift();
  }
}

function termPad2(n) {
  return n < 10 ? "0" + n : "" + n;
}

function termTokens(line) {
  var out = [];
  var cur = "";
  for (var i = 0; i < line.length; i++) {
    var c = line.charAt(i);
    if (c === " " || c === "\t" || c === "\r") {
      if (cur.length) {
        out.push(cur);
        cur = "";
      }
    } else {
      cur += c;
    }
  }
  if (cur.length) {
    out.push(cur);
  }
  return out;
}

function termActiveUser() {
  if (typeof YUI.readFile !== "function") {
    return "";
  }
  try {
    var name = YUI.readFile("/etc/active-user") || "";
    return String(name).replace(/\s+/g, "");
  } catch (e) {
    return "";
  }
}

function termActiveUid() {
  if (typeof YUI.readFile !== "function") {
    return "";
  }
  var raw = "";
  try {
    raw = YUI.readFile("/proc/ps") || "";
  } catch (e) {
    return "";
  }
  if (!raw) {
    return "";
  }
  var lines = String(raw).split("\n");
  for (var i = 0; i < lines.length; i++) {
    var tok = termTokens(lines[i]);
    if (tok.length >= 10 && tok[5] === "user" && tok[9] && tok[9] !== "0") {
      return tok[9];
    }
  }
  return "";
}

function termExecute(raw) {
  var cmdline = termTrim(raw);
  if (!cmdline) {
    termPush("$ (empty)");
    termPush("Type a command, for example: help");
    termRender();
    return;
  }
  TermState.count++;
  TermState.last = cmdline;
  if (cmdline === "clear") {
    TermState.lines = [];
    termRender();
    YUI.log("[terminal] clear");
    return;
  }
  termPush("$ " + cmdline);
  var sp = cmdline.indexOf(" ");
  var cmd = sp >= 0 ? cmdline.substring(0, sp) : cmdline;
  var rest = sp >= 0 ? termTrim(cmdline.substring(sp + 1)) : "";
  if (cmd === "help") {
    termPush("Available commands:");
    termPush("  help          show this help");
    termPush("  ls [path]     list a directory (default /apps/yui-shell)");
    termPush("  uname         system and runtime info");
    termPush("  who           show active session user");
    termPush("  date          epoch milliseconds from Date.now()");
    termPush("  echo <text>   print text");
    termPush("  apps          installed YUI apps");
    termPush("  pwd           print working directory");
    termPush("  about         about YUI Shell");
    termPush("  clear         clear the terminal");
  } else if (cmd === "ls") {
    var path = rest || "/apps/yui-shell";
    var entries = YUI.listDir(path);
    if (!entries) {
      termPush("ls: cannot open " + path);
    } else if (entries.length === 0) {
      termPush("(empty directory)");
    } else {
      var names = [];
      for (var i = 0; i < entries.length; i++) {
        names.push(entries[i].name + (entries[i].isDir ? "/" : ""));
      }
      termPush(path + ":");
      var line = "";
      for (var j = 0; j < names.length; j++) {
        if (line.length + names[j].length > 76) {
          termPush(line);
          line = "";
        }
        line += (line ? "  " : "") + names[j];
      }
      if (line) {
        termPush(line);
      }
    }
  } else if (cmd === "uname") {
    termPush("YUI Shell 0.1.0 aarch64 EL0 microkernel");
    termPush("runtime: mquickjs · backend: xclient · display: 1280x720");
  } else if (cmd === "who") {
    var whoName = termActiveUser();
    var whoUid = termActiveUid();
    if (!whoName && !whoUid) {
      termPush("who: no active session");
    } else if (whoName) {
      termPush(whoName + "   tty0   " + (whoUid ? "uid=" + whoUid : "active"));
    } else {
      termPush("uid=" + whoUid + "   tty0   active");
    }
  } else if (cmd === "date") {
    termPush("epoch-ms: " + Date.now());
  } else if (cmd === "echo") {
    termPush(rest);
  } else if (cmd === "apps") {
    termPush("Files · Task Manager · Terminal · Editor · Browser · Music · Gallery · Store · Settings");
  } else if (cmd === "pwd") {
    termPush("/");
  } else if (cmd === "about") {
    termPush("YUI Shell — JSON UI + JS logic on OS-Anything EL0.");
  } else {
    termPush("term: command not found: " + cmd);
    termPush("try 'help' for the command list");
  }
  termRender();
  YUI.log("[terminal] " + cmdline);
}

function termRunClick() {
  var raw = YUI.getText("term_input");
  termExecute(raw);
  YUI.setText("term_input", "");
}

function termChipClick(layerId) {
  if (!layerId) return;
  if (layerId === "term_chip_help") termExecute("help");
  else if (layerId === "term_chip_ls") termExecute("ls");
  else if (layerId === "term_chip_uname") termExecute("uname");
  else if (layerId === "term_chip_date") termExecute("date");
  else if (layerId === "term_chip_clear") termExecute("clear");
}
