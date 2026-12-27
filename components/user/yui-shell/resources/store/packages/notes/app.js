var NOTES_DATA = [
  { title: "Welcome to YUI", text: "Welcome to YUI Shell!\n\nThis Notes app was installed from the local App Store package.\nIt is described by app.json and driven by JavaScript through YUI.update." },
  { title: "Shell checklist", text: "Shell checklist\n\n- JSON UI layout\n- mquickjs app logic\n- Dynamic app registry\n- Local package store\n- 1280 x 720 EL0 desktop" },
  { title: "Package metadata", text: "{\n  \"id\": \"notes\",\n  \"order\": 210,\n  \"dock\": false,\n  \"source\": \"store/packages/notes\"\n}" }
];

var NotesState = {
  index: 0
};

function notesCountLines(text) {
  if (!text) return 0;
  var n = 1;
  for (var i = 0; i < text.length; i++) {
    if (text.charAt(i) === "\n") n++;
  }
  return n;
}

function notesUpdateStatus() {
  var text = YUI.getText("notes_text");
  if (text === null || typeof text === "undefined") text = "";
  YUI.setText("notes_status", text.length + " chars · " + notesCountLines(text) + " lines");
}

function notesLoad() {
  NotesState.index = 0;
  YUI.log("[notes] onLoad");
  notesOpen(0);
}

function notesOpen(idx) {
  if (idx < 0 || idx >= NOTES_DATA.length) return;
  NotesState.index = idx;
  var note = NOTES_DATA[idx];
  YUI.setText("notes_doc_title", note.title);
  YUI.setText("notes_text", note.text);
  for (var i = 0; i < NOTES_DATA.length; i++) {
    YUI.update({
      target: "notes_item_" + i,
      change: { variant: "note-item" + (i === idx ? " note-on" : "") }
    });
  }
  notesUpdateStatus();
  YUI.log("[notes] open " + note.title);
}

function notesClick(layerId) {
  if (!layerId || layerId.indexOf("notes_item_") !== 0) return;
  var idx = parseInt(layerId.substring(11), 10);
  if (isNaN(idx)) return;
  notesOpen(idx);
}

function notesChange(layerId) {
  notesUpdateStatus();
}
