// SPDX-License-Identifier: AGPL-3.0-or-later
.pragma library

// All points are enclosure centres in scene units. The header, labels and
// toolbar are outside the equipment. Scaling the scene never changes its aspect.
function size(kind) {
    switch (kind) {
    case "input":
    case "output": return { w: 56, h: 56 }
    case "amp":
    case "capture": return { w: 704, h: 191 }
    case "cabinet": return { w: 142, h: 155 }
    case "compressor": return { w: 152, h: 163 }
    default: return { w: 138, h: 163 }
    }
}

function snap(n, grid) {
    return grid ? 24 * Math.round(n / 24) : n
}

function bounds(nodes, points) {
    let l = Infinity, t = Infinity, r = -Infinity, b = -Infinity
    for (const n of nodes) {
        const p = points[n.id]
        if (!p)
            continue
        const half = Math.max(n.w / 2, 45)
        l = Math.min(l, p.x - half)
        r = Math.max(r, p.x + half)
        t = Math.min(t, p.y - n.h / 2 - (n.w > 200 ? 44 : 10))
        b = Math.max(b, p.y + n.h / 2 + (n.w > 200 ? 10 : 38))
    }
    return { x: (l + r) / 2, y: (t + b) / 2, w: r - l, h: b - t }
}

function fitted(box, w, h) {
    return Math.max(0.08, Math.min(1.25, (w - 28) / box.w, (h - 12) / box.h))
}

// Try a row, paired pedals, then wrapped rows at the requested zoom. Keep
// signal order even when two consecutive pedals share a column.
function arrange(nodes, w, h, grid, zoom) {
    const up = v => grid ? Math.ceil(v / 24) * 24 : v
    const limit = zoom > 0 ? (w - 28) / zoom : Infinity
    let best = null
    for (const pair of [false, true]) {
        const columns = []
        for (let i = 0; i < nodes.length; ++i) {
            const n = nodes[i]
            const next = nodes[i + 1]
            const small = p => p && p.w < 200 && p.w > 56 && p.kind !== "cabinet"
            const two = pair && small(n) && small(next)
            columns.push({ first: n, second: two ? next : null,
                           half: Math.max(n.w, two ? next.w : 90) / 2 })
            if (two)
                ++i
        }
        const points = {}
        let x = 0, y = 0, last = 0, top = 0, extent = 0
        for (const col of columns) {
            let at = x + up(last + col.half + 26)
            const depth = col.second ? 222 : col.first.w > 200 ? 150 : 120
            if (last && at + col.half > limit) {
                y += up(extent + 36 + (pair ? 222 : 150))
                extent = 0
                last = 0
                at = up(col.half)
            }
            x = last === 0 ? up(col.half) : at
            top = col.second ? 120 : 0
            points[col.first.id] = { x: x, y: y - top }
            if (col.second)
                points[col.second.id] = { x: x + 24, y: y + top }
            last = col.half + (col.second ? 24 : 0)
            extent = Math.max(extent, depth)
        }
        if (columns[1]?.second)
            points[0].y = points[columns[1].first.id].y
        const box = bounds(nodes, points)
        const fit = fitted(box, w, h)
        if (!best || fit > best.fit)
            best = { points: points, box: box, fit: fit }
        if (zoom > 0 && fit >= zoom)
            break
    }
    return best
}

function bend(x1, x2) {
    return Math.max(30, Math.min(150, Math.abs(x2 - x1) * 0.53 + 12))
}

// Match the cubic drawn by RigCable, including wires going back to the left.
function near(x, y, x1, y1, x2, y2, radius, loop) {
    const dx = loop ? Math.abs(loop) : bend(x1, x2)
    if (y < Math.min(y1, y2) - radius || y > Math.max(y1, y2) + radius ||
        x < Math.min(x1, x2 - dx) - radius || x > Math.max(x1 + dx, x2) + radius)
        return false
    let a = x1, b = y1
    for (let i = 1; i <= 24; ++i) {
        const t = i / 24, u = 1 - t, f = t * t * (3 - 2 * t)
        const c = x1 + f * (x2 - x1) + 3 * t * u * (loop || (u - t) * dx)
        const d = y1 + f * (y2 - y1)
        const vx = c - a, vy = d - b
        const s = Math.max(0, Math.min(1, ((x-a)*vx + (y-b)*vy) / (vx*vx + vy*vy || 1)))
        if (Math.hypot(a + s*vx - x, b + s*vy - y) <= radius)
            return true
        a = c
        b = d
    }
    return false
}

// A new unit needs a clear landing place even on a short cable. Search
// outward from the pointer. Keep existing equipment where the player put it.
function vacant(nodes, points, id, d, x, y, grid) {
    const free = (cx, cy) => !nodes.some(n => {
        const p = points[n.id]
        return n.id !== id && p && Math.abs(p.x - cx) < (n.w + d.w) / 2 + 16 &&
               Math.abs(p.y - cy) < (n.h + d.h) / 2 + (n.w > 200 || d.w > 200 ? 62 : 34)
    })
    const originX = snap(x, grid), originY = snap(y, grid)
    if (free(originX, originY))
        return { x: originX, y: originY }
    for (let r = 1; r <= 24; ++r) {
        for (let i = 0; i < 8 * r; ++i) {
            const a = i * Math.PI / (4 * r)
            const cx = originX + Math.round(r * Math.cos(a)) * 24
            const cy = originY + Math.round(r * Math.sin(a)) * 24
            if (free(cx, cy))
                return { x: cx, y: cy }
        }
    }
    const box = bounds(nodes, points)
    return { x: snap(box.x + (box.w + d.w) / 2 + 36, grid), y: originY }
}
