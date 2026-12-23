// SPDX-License-Identifier: GPL-3.0-or-later
.pragma library

// logins outside GitHub are stored as login@host (see forgejo.h)
function host(login) {
    const at = login.lastIndexOf("@");
    return at < 0 ? "github.com" : login.slice(at + 1);
}

function bare(login) {
    const at = login.lastIndexOf("@");
    return at < 0 ? login : login.slice(0, at);
}
