// SPDX-License-Identifier: GPL-3.0-or-later
.pragma library

// pages pushed as instances: StackView does not destroy them on pop, so "forward" can push them again
const kept = new Set();

function open(stack, name, props) {
    const page = Qt.createComponent("org.kde.trackberg", name).createObject(null, props || {});
    kept.add(page);
    return stack.push(page);
}

function forwardable(page) {
    return kept.has(page);
}

function release(page) {
    if (kept.delete(page)) {
        page.destroy();
    }
}
