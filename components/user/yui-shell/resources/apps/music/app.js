var MUSIC_TRACKS = [
  { title: "Midnight Glass", artist: "YUI Synthwave", album: "Neon Horizon · 2026", dur: 204, elapsed: 42 },
  { title: "EL0 Pulse", artist: "Kernel Collective", album: "Bare Metal · 2026", dur: 187, elapsed: 19 },
  { title: "Microkernel Dreams", artist: "AArch64 Quartet", album: "Ring Zero · 2026", dur: 243, elapsed: 75 }
];

var MusicState = {
  index: 0,
  playing: false,
  shuffle: false,
  repeat: false,
  volume: 70
};

function musicFormatTime(sec) {
  var m = Math.floor(sec / 60);
  var s = sec % 60;
  return m + ":" + (s < 10 ? "0" + s : "" + s);
}

function musicLoad() {
  if (typeof Shell !== "undefined" && Shell && typeof Shell.volume === "number") {
    MusicState.volume = Shell.volume;
  }
  MusicState.index = 0;
  MusicState.playing = false;
  YUI.log("[music] onLoad");
  musicRender();
}

function musicRender() {
  var i = MusicState.index;
  var t = MUSIC_TRACKS[i];
  var progressW = Math.round(600 * t.elapsed / t.dur);
  var volumeW = Math.round(280 * MusicState.volume / 100);
  var updates = [
    { target: "music_title", change: { text: t.title } },
    { target: "music_artist", change: { text: t.artist } },
    { target: "music_album", change: { text: t.album } },
    { target: "music_main_title", change: { text: t.title } },
    { target: "music_main_artist", change: { text: t.artist } },
    { target: "music_elapsed", change: { text: musicFormatTime(t.elapsed) } },
    { target: "music_duration", change: { text: musicFormatTime(t.dur) } },
    { target: "music_progress_fill", change: { size: [progressW, 6] } },
    { target: "music_play_btn", change: { text: MusicState.playing ? "Pause" : "Play" } },
    { target: "music_state_label", change: { text: MusicState.playing ? "Playing" : "Paused",
                                             color: MusicState.playing ? "#a6e3a1" : "#f9e2af" } },
    { target: "music_shuffle_btn", change: {
        bgColor: MusicState.shuffle ? "#89B4FA33" : "#FFFFFF12",
        color: MusicState.shuffle ? "#dbe7ff" : "#b8c0cf" } },
    { target: "music_repeat_btn", change: {
        bgColor: MusicState.repeat ? "#89B4FA33" : "#FFFFFF12",
        color: MusicState.repeat ? "#dbe7ff" : "#b8c0cf" } },
    { target: "music_volume_label", change: { text: MusicState.volume + "%" } },
    { target: "music_volume_fill", change: { size: [volumeW, 6] } },
    { target: "quick_value_volume", change: { text: MusicState.volume + "%" } }
  ];
  for (var c = 0; c < 3; c++) {
    updates.push({ target: "music_cover_" + c, change: { visible: c === i } });
    updates.push({ target: "music_track_" + c, change: { bgColor: c === i ? "#FFFFFF1A" : "#FFFFFF0A" } });
  }
  YUI.update(updates);
  if (typeof Shell !== "undefined" && Shell) {
    Shell.volume = MusicState.volume;
  }
}

function musicTrackIndex(layerId) {
  var prefix = "music_track_";
  if (layerId.indexOf(prefix) !== 0) return -1;
  var ch = layerId.charAt(prefix.length);
  if (ch < "0" || ch > "9") return -1;
  var idx = ch - 0;
  return idx >= 0 && idx < 3 ? idx : -1;
}

function musicClick(layerId) {
  if (!layerId) return;
  if (layerId === "music_play_btn") {
    MusicState.playing = !MusicState.playing;
    YUI.log("[music] " + (MusicState.playing ? "play" : "pause"));
  } else if (layerId === "music_next_btn") {
    MusicState.index = (MusicState.index + 1) % 3;
    YUI.log("[music] next " + MUSIC_TRACKS[MusicState.index].title);
  } else if (layerId === "music_prev_btn") {
    MusicState.index = (MusicState.index + 2) % 3;
    YUI.log("[music] prev " + MUSIC_TRACKS[MusicState.index].title);
  } else if (layerId === "music_shuffle_btn") {
    MusicState.shuffle = !MusicState.shuffle;
  } else if (layerId === "music_repeat_btn") {
    MusicState.repeat = !MusicState.repeat;
  } else if (layerId === "music_vol_down") {
    MusicState.volume = Math.max(0, MusicState.volume - 10);
  } else if (layerId === "music_vol_up") {
    MusicState.volume = Math.min(100, MusicState.volume + 10);
  } else {
    var idx = musicTrackIndex(layerId);
    if (idx >= 0) {
      MusicState.index = idx;
      YUI.log("[music] track " + MUSIC_TRACKS[idx].title);
    } else {
      return;
    }
  }
  musicRender();
}
