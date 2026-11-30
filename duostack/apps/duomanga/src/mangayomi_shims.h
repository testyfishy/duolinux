#pragma once

namespace duomanga {

// Returns the self-contained JavaScript compatibility layer loaded once into
// the embedded QuickJS-NG context to provide Mangayomi JS extension APIs:
//   - MProvider base class
//   - Client (HTTP get/post/put/delete/head bridged to Qt QNetworkAccessManager)
//   - Document / Element (Jsoup-style HTML5 + CSS selector DOM engine)
//   - SharedPreferences (persisted per-library/per-extension)
//   - Cheerio & fetch compatibility + URL/atob/btoa polyfills
const char *mangayomiRuntimeShimsJs();

} // namespace duomanga
