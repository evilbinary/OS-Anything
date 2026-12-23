var GALLERY_ITEMS = [
  { title: "Aurora Fields", meta: "Landscape · 1280×720 · 2.4 MB", desc: "Northern lights over quiet hills." },
  { title: "Copper Dunes", meta: "Landscape · 1280×720 · 2.1 MB", desc: "Warm desert ridges at sunset." },
  { title: "Glass Harbor", meta: "City · 1280×720 · 2.8 MB", desc: "Blue waterfront skyline at dusk." },
  { title: "Lumen Bloom", meta: "Abstract · 1280×720 · 1.9 MB", desc: "Soft rings of light on deep teal." },
  { title: "Violet Ridge", meta: "Abstract · 1280×720 · 2.2 MB", desc: "Layered waves in violet and rose." },
  { title: "Solar Drift", meta: "Abstract · 1280×720 · 2.0 MB", desc: "Golden orbit lines over dark blue." }
];

var GalleryState = {
  index: 0,
  favorites: {}
};

function galleryLoad() {
  GalleryState.index = 0;
  GalleryState.favorites = {};
  YUI.log("[gallery] onLoad");
  galleryRender();
}

function galleryRender() {
  var i = GalleryState.index;
  var item = GALLERY_ITEMS[i];
  var fav = !!GalleryState.favorites[i];
  var updates = [
    { target: "gallery_preview_title", change: { text: item.title } },
    { target: "gallery_preview_meta", change: { text: item.meta } },
    { target: "gallery_preview_desc", change: { text: item.desc } },
    { target: "gallery_fav_btn", change: {
        text: fav ? "Favorited" : "Favorite",
        bgColor: fav ? "#89B4FA33" : "#FFFFFF12",
        color: fav ? "#dbe7ff" : "#dfe5f0" } }
  ];
  for (var k = 0; k < 6; k++) {
    var selected = k === i;
    updates.push({
      target: "gallery_tile_" + k,
      change: { bgColor: selected ? "#89B4FA2E" : "#FFFFFF0A" }
    });
  }
  /* Keep preview visibility updates last so the batch relayouts preview_panel. */
  for (var p = 0; p < 6; p++) {
    updates.push({ target: "gallery_preview_img_" + p, change: { visible: p === i } });
  }
  YUI.update(updates);
}

function galleryIndexFromLayer(layerId) {
  var prefixes = ["gallery_tile_", "gallery_thumb_", "gallery_cap_", "gallery_kind_", "gallery_hit_"];
  for (var p = 0; p < prefixes.length; p++) {
    var prefix = prefixes[p];
    if (layerId.indexOf(prefix) === 0) {
      var ch = layerId.charAt(prefix.length);
      if (ch >= "0" && ch <= "5") return ch - 0;
    }
  }
  return -1;
}

function galleryClick(layerId) {
  if (!layerId) return;
  if (layerId === "gallery_prev_btn") {
    GalleryState.index = (GalleryState.index + 5) % 6;
  } else if (layerId === "gallery_next_btn") {
    GalleryState.index = (GalleryState.index + 1) % 6;
  } else if (layerId === "gallery_fav_btn") {
    GalleryState.favorites[GalleryState.index] = !GalleryState.favorites[GalleryState.index];
  } else {
    var idx = galleryIndexFromLayer(layerId);
    if (idx < 0) return;
    GalleryState.index = idx;
  }
  galleryRender();
  YUI.log("[gallery] " + GALLERY_ITEMS[GalleryState.index].title +
          (GalleryState.favorites[GalleryState.index] ? " ★" : ""));
}
