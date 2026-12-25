/* Task Manager app — live process monitor backed by /proc/ps. */

var TASKS_ROW_COUNT = 8;
var TASKS_ACCENT = "#0A84FF";

var TasksState = {
  all: [],
  tasks: [],
  selected: -1,
  filter: "all"
};

function tasksLoad() {
  YUI.log("[tasks] onLoad");
  TasksState.filter = "all";
  TasksState.selected = -1;
  tasksUpdateFilterButtons();
  tasksRefresh();
}

function tasksTrim(s) {
  if (!s) {
    return "";
  }
  var a = 0;
  var b = s.length;
  while (a < b && (s.charAt(a) === " " || s.charAt(a) === "\t" ||
                   s.charAt(a) === "\r")) {
    a++;
  }
  while (b > a && (s.charAt(b - 1) === " " || s.charAt(b - 1) === "\t" ||
                   s.charAt(b - 1) === "\r")) {
    b--;
  }
  return s.substring(a, b);
}

function tasksEndsWith(s, suffix) {
  return s.length >= suffix.length &&
         s.substring(s.length - suffix.length) === suffix;
}

function tasksTitleCase(s) {
  if (!s) {
    return "—";
  }
  return s.charAt(0).toUpperCase() + s.substring(1);
}

function tasksTokenize(line) {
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

function tasksParseMemKb(raw) {
  if (!raw) {
    return 0;
  }
  var s = String(raw);
  var mult = 1;
  if (tasksEndsWith(s, "M") || tasksEndsWith(s, "m")) {
    mult = 1024;
    s = s.substring(0, s.length - 1);
  } else if (tasksEndsWith(s, "K") || tasksEndsWith(s, "k")) {
    s = s.substring(0, s.length - 1);
  } else if (tasksEndsWith(s, "G") || tasksEndsWith(s, "g")) {
    mult = 1024 * 1024;
    s = s.substring(0, s.length - 1);
  }
  var v = parseFloat(s);
  if (isNaN(v) || v < 0) {
    return 0;
  }
  return Math.round(v * mult);
}

function tasksFormatMem(kb) {
  if (kb >= 1024) {
    return (Math.round(kb / 102.4) / 10) + " MB";
  }
  return Math.round(kb) + " KB";
}

function tasksParse(raw) {
  var out = [];
  if (!raw || typeof raw === "undefined") {
    return out;
  }
  var lines = String(raw).split("\n");
  for (var i = 0; i < lines.length; i++) {
    var line = tasksTrim(lines[i]);
    if (!line) {
      continue;
    }
    var tok = tasksTokenize(line);
    if (tok.length < 9) {
      continue;
    }
    if (tok[0] === "PID") {
      continue;
    }
    var pid = parseInt(tok[0], 10);
    if (isNaN(pid)) {
      continue;
    }
    var cpuText = tok[8];
    if (tasksEndsWith(cpuText, "%")) {
      cpuText = cpuText.substring(0, cpuText.length - 1);
    }
    var cpuPct = parseInt(cpuText, 10);
    if (isNaN(cpuPct)) {
      cpuPct = 0;
    }
    out.push({
      pid: pid,
      ppid: parseInt(tok[1], 10) || 0,
      name: tok[2],
      state: tok[3],
      core: parseInt(tok[4], 10) || 0,
      level: tok[5],
      memRaw: tok[6],
      memKb: tasksParseMemKb(tok[6]),
      exit: parseInt(tok[7], 10) || 0,
      cpuPct: cpuPct,
      uid: parseInt(tok[9], 10) || 0
    });
  }
  return out;
}

function tasksSort(list) {
  for (var i = 0; i < list.length; i++) {
    for (var j = i + 1; j < list.length; j++) {
      var a = list[i];
      var b = list[j];
      var swap = false;
      if (b.cpuPct > a.cpuPct) {
        swap = true;
      } else if (b.cpuPct === a.cpuPct && b.memKb > a.memKb) {
        swap = true;
      } else if (b.cpuPct === a.cpuPct && b.memKb === a.memKb &&
                 b.pid < a.pid) {
        swap = true;
      }
      if (swap) {
        list[i] = list[j];
        list[j] = a;
      }
    }
  }
  return list;
}

function tasksRefresh() {
  var raw = YUI.readFile("/proc/ps");
  var list = tasksParse(raw);
  tasksSort(list);
  TasksState.all = list;
  TasksState.selected = -1;
  tasksApplyFilter();
  YUI.log("[tasks] loaded " + list.length + " tasks");
}

function tasksApplyFilter() {
  var out = [];
  var f = TasksState.filter;
  for (var i = 0; i < TasksState.all.length; i++) {
    var t = TasksState.all[i];
    if (f === "user" && t.level !== "user") {
      continue;
    }
    if (f === "kernel" && t.level !== "kernel") {
      continue;
    }
    out.push(t);
  }
  TasksState.tasks = out;
  TasksState.selected = -1;
  tasksRender();
}

function tasksStateToken(state) {
  if (state === "runnable") {
    return "state-runnable";
  }
  if (state === "blocked") {
    return "state-blocked";
  }
  if (state === "dead") {
    return "state-dead";
  }
  if (state === "stopped") {
    return "state-stopped";
  }
  return "state-unknown";
}

function tasksRowVariant(r, sel) {
  if (sel) {
    return "task-row task-row-sel";
  }
  return r % 2 === 0 ? "task-row task-row-alt" : "task-row";
}

function tasksRender() {
  var all = TasksState.all;
  var total = all.length;
  var runnable = 0;
  var kernel = 0;
  var user = 0;
  var cpuSum = 0;
  var memSum = 0;
  for (var a = 0; a < total; a++) {
    if (all[a].state === "runnable") {
      runnable++;
    }
    if (all[a].level === "kernel") {
      kernel++;
    } else {
      user++;
    }
    cpuSum += all[a].cpuPct;
    memSum += all[a].memKb;
  }
  var tasks = TasksState.tasks;
  var shown = tasks.length < TASKS_ROW_COUNT ? tasks.length : TASKS_ROW_COUNT;
  var updates = [
    { target: "tasks_cpu_value", change: { text: Math.round(cpuSum) + "%" } },
    { target: "tasks_cpu_sub", change: { text: "across " + total + (total === 1 ? " task" : " tasks") } },
    { target: "tasks_mem_value", change: { text: tasksFormatMem(memSum) } },
    { target: "tasks_mem_sub", change: { text: "resident · " + user + " user " + (user === 1 ? "task" : "tasks") } },
    { target: "tasks_count_value", change: { text: "" + total } },
    { target: "tasks_count_sub", change: { text: runnable + " runnable" } },
    { target: "tasks_kernel_value", change: { text: "" + kernel } },
    { target: "tasks_kernel_sub", change: { text: "of " + total + " tasks" } }
  ];

  for (var r = 0; r < TASKS_ROW_COUNT; r++) {
    var rowId = "tasks_row_" + r;
    if (r < shown) {
      var t = tasks[r];
      var sel = r === TasksState.selected;
      var name = t.name;
      if (name.length > 22) {
        name = name.substring(0, 21) + "…";
      }
      var selSuffix = sel ? " task-row-sel" : "";
      updates.push({
        target: rowId,
        change: { visible: true, variant: tasksRowVariant(r, sel) }
      });
      updates.push({
        target: rowId + "_name",
        change: { text: name, variant: "task-cell task-name" + selSuffix }
      });
      updates.push({
        target: rowId + "_pid",
        change: { text: "" + t.pid, variant: "task-cell" + selSuffix }
      });
      updates.push({
        target: rowId + "_uid",
        change: { text: "" + t.uid, variant: "task-cell" + selSuffix }
      });
      updates.push({
        target: rowId + "_state",
        change: {
          text: tasksTitleCase(t.state),
          variant: "task-cell task-state " + tasksStateToken(t.state) + selSuffix
        }
      });
      updates.push({
        target: rowId + "_cpu",
        change: {
          text: t.cpuPct + "%",
          variant: "task-cell task-cpu" + (t.cpuPct > 0 ? " cpu-hot" : "") + selSuffix
        }
      });
      updates.push({
        target: rowId + "_mem",
        change: { text: t.memRaw, variant: "task-cell" + selSuffix }
      });
      updates.push({
        target: rowId + "_level",
        change: { text: t.level, variant: "task-cell" + selSuffix }
      });
      updates.push({
        target: rowId + "_core",
        change: { text: "" + t.core, variant: "task-cell" + selSuffix }
      });
      updates.push({
        target: rowId + "_ppid",
        change: { text: "" + t.ppid, variant: "task-cell" + selSuffix }
      });
      updates.push({
        target: rowId + "_exit",
        change: { text: "" + t.exit, variant: "task-cell" + selSuffix }
      });
    } else {
      updates.push({ target: rowId, change: { visible: false } });
    }
  }

  var emptyText = TasksState.filter === "all"
      ? "No tasks reported by /proc/ps."
      : "No " + TasksState.filter + " tasks in this snapshot.";
  updates.push({
    target: "tasks_empty_label",
    change: { visible: tasks.length === 0, text: emptyText }
  });

  var pageText = "Showing " + shown + " of " + tasks.length +
                 (tasks.length === 1 ? " task" : " tasks");
  if (TasksState.filter !== "all") {
    pageText += " · " + TasksState.filter;
  } else {
    pageText += " · sorted by CPU";
  }
  updates.push({ target: "tasks_page_label", change: { text: pageText } });

  var detailText = "Select a task to inspect its details";
  if (TasksState.selected >= 0 && TasksState.selected < shown) {
    var d = tasks[TasksState.selected];
    detailText = "PID " + d.pid + " · " + d.name + " · " +
                 tasksTitleCase(d.state) + " · " + d.level +
                 " · UID " + d.uid +
                 " · CPU " + d.cpuPct + "% · Memory " + d.memRaw +
                 " · PPID " + d.ppid + " · Core " + d.core +
                 " · Exit " + d.exit;
  }
  updates.push({ target: "tasks_detail", change: { text: detailText } });

  YUI.update(updates);
}

function tasksUpdateFilterButtons() {
  var filters = ["all", "user", "kernel"];
  var updates = [];
  for (var i = 0; i < filters.length; i++) {
    var k = filters[i];
    var active = k === TasksState.filter;
    updates.push({
      target: "tasks_filter_" + k,
      change: { variant: "filter-btn" + (active ? " filter-on" : "") }
    });
  }
  YUI.update(updates);
}

function tasksFilterClick(layerId) {
  if (!layerId || layerId.indexOf("tasks_filter_") !== 0) {
    return;
  }
  var key = layerId.substring("tasks_filter_".length);
  if (key !== "all" && key !== "user" && key !== "kernel") {
    return;
  }
  TasksState.filter = key;
  tasksUpdateFilterButtons();
  tasksApplyFilter();
  YUI.log("[tasks] filter " + key);
}

function tasksRowClick(layerId) {
  if (!layerId || layerId.indexOf("tasks_row_") !== 0) {
    return;
  }
  var ch = layerId.charAt(10);
  if (ch < "0" || ch > "9") {
    return;
  }
  var index = ch - "0";
  if (index < 0 || index >= TasksState.tasks.length ||
      index >= TASKS_ROW_COUNT) {
    return;
  }
  TasksState.selected = index;
  tasksRender();
  var t = TasksState.tasks[index];
  YUI.log("[tasks] select pid=" + t.pid + " " + t.name);
}

function tasksRefreshClick() {
  tasksRefresh();
  YUI.log("[tasks] refresh");
}
