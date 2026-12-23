var EDITOR_SAMPLES = [
  {
    name: "sample.json",
    text: "{\n  \"name\": \"YUI Shell\",\n  \"version\": \"0.1.0\",\n  \"runtime\": \"mquickjs\",\n  \"display\": [1280, 720],\n  \"apps\": [\n    \"Files\",\n    \"Terminal\",\n    \"Editor\",\n    \"Browser\",\n    \"Music\",\n    \"Gallery\",\n    \"Store\",\n    \"Settings\"\n  ],\n  \"offline\": true\n}"
  },
  {
    name: "package.json",
    text: "{\n  \"name\": \"yui-demo\",\n  \"private\": true,\n  \"theme\": \"mocha\",\n  \"components\": 26,\n  \"scripts\": {\n    \"run\": \"osa run --system yui-shell-qemu\"\n  }\n}"
  }
];

var EditorState = {
  sampleIndex: 0,
  fileName: "sample.json"
};

function editorCountLines(text) {
  if (!text) return 0;
  var n = 1;
  for (var i = 0; i < text.length; i++) {
    if (text.charAt(i) === "\n") n++;
  }
  return n;
}

function editorUpdateStats(prefix) {
  var text = YUI.getText("editor_text");
  if (text === null || typeof text === "undefined") text = "";
  var lines = editorCountLines(text);
  var stats = (prefix ? prefix + " · " : "") + lines + " lines · " + text.length + " chars · UTF-8 · JSON";
  YUI.setText("editor_stats", stats);
}

function editorApplyText(text, fileName, note) {
  EditorState.fileName = fileName;
  YUI.setText("editor_text", text);
  YUI.setText("editor_file_label", fileName);
  YUI.setText("editor_note", note);
  editorUpdateStats("");
}

function editorPad(level) {
  var out = "";
  for (var i = 0; i < level; i++) out += "  ";
  return out;
}

function editorPretty(value, level) {
  if (value === null) return "null";
  var t = typeof value;
  if (t === "string") return JSON.stringify(value);
  if (t === "number" || t === "boolean") return String(value);
  if (t === "object") {
    var pad = editorPad(level);
    var childPad = pad + "  ";
    if (typeof value.length === "number") {
      if (value.length === 0) return "[]";
      var alines = [];
      for (var a = 0; a < value.length; a++) {
        alines.push(childPad + editorPretty(value[a], level + 1));
      }
      return "[\n" + alines.join(",\n") + "\n" + pad + "]";
    }
    var keys = [];
    for (var k in value) {
      keys.push(k);
    }
    if (keys.length === 0) return "{}";
    var olines = [];
    for (var j = 0; j < keys.length; j++) {
      olines.push(childPad + JSON.stringify(keys[j]) + ": " + editorPretty(value[keys[j]], level + 1));
    }
    return "{\n" + olines.join(",\n") + "\n" + pad + "}";
  }
  return JSON.stringify(value);
}

function editorLoad() {
  EditorState.sampleIndex = 0;
  YUI.log("[editor] onLoad");
  editorApplyText(EDITOR_SAMPLES[0].text, EDITOR_SAMPLES[0].name, "Ready · JSON highlighting");
}

function editorChange(layerId) {
  editorUpdateStats("");
}

function editorClick(layerId) {
  if (layerId === "editor_new_btn") {
    editorApplyText("", "untitled.json", "New document");
  } else if (layerId === "editor_sample_btn") {
    EditorState.sampleIndex = (EditorState.sampleIndex + 1) % EDITOR_SAMPLES.length;
    var sample = EDITOR_SAMPLES[EditorState.sampleIndex];
    editorApplyText(sample.text, sample.name, "Opened sample");
  } else if (layerId === "editor_format_btn") {
    var raw = YUI.getText("editor_text");
    if (!raw) {
      raw = "";
    }
    try {
      var parsed = JSON.parse(raw);
      var formatted = editorPretty(parsed, 0);
      YUI.setText("editor_text", formatted);
      YUI.setText("editor_note", "Formatted OK");
      editorUpdateStats("Formatted");
      YUI.log("[editor] format ok");
    } catch (err) {
      YUI.setText("editor_note", "Format error: invalid JSON");
      editorUpdateStats("Invalid");
      YUI.log("[editor] format error");
    }
  }
}
