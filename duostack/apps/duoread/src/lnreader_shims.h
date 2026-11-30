#pragma once

namespace duoread {

// Returns the self-contained LNReader v3 JavaScript runtime shims:
// - URL / URLSearchParams / Headers / FormData / TextEncoder / TextDecoder / atob / btoa
// - htmlparser2 (Parser) + cheerio (load + full CSS selector & jQuery-like DOM API)
// - dayjs + urlencode + @libs/fetch + @libs/storage + @libs/novelStatus + @libs/filterInputs
// - @libs/defaultCover + @libs/isAbsoluteUrl + @libs/pluginError + @libs/utils + @libs/aes
// - __duoLoadPlugin(id, code) and __duoInvokePlugin(id, method, argsJson)
const char *lnReaderRuntimeShimsJs();

} // namespace duoread
