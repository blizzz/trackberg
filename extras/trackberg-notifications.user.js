// ==UserScript==
// @name         GitHub notifications → Trackberg
// @namespace    org.kde.trackberg
// @version      1.0
// @description  Opens Trackberg's inbox instead of github.com/notifications
// @license      GPL-3.0-or-later
// @match        https://github.com/*
// @run-at       document-start
// @grant        window.close
// ==/UserScript==

(function () {
    "use strict";

    const target = "trackberg://inbox";

    function isNotifications(url) {
        try {
            const u = new URL(url, location.href);
            return u.origin === "https://github.com" && /^\/notifications(\/|$)/.test(u.pathname);
        } catch (e) {
            return false;
        }
    }

    if (isNotifications(location.href)) {
        location.href = target;
        setTimeout(() => (history.length > 1 ? history.back() : window.close()), 500);
        return;
    }

    document.addEventListener("click", (event) => {
        if (event.button !== 0 || event.ctrlKey || event.metaKey || event.shiftKey || event.altKey) {
            return;
        }
        const link = event.target.closest && event.target.closest("a[href]");
        if (link && isNotifications(link.href)) {
            event.preventDefault();
            event.stopImmediatePropagation();
            location.href = target;
        }
    }, true);

    document.addEventListener("turbo:before-visit", (event) => {
        if (isNotifications(event.detail && event.detail.url)) {
            event.preventDefault();
            location.href = target;
        }
    }, true);
})();
