.pragma library

// Small text helpers the screens share.

function songLine(s) {
    return s ? (s.title || "") + (s.artist ? " — " + s.artist : "") : ""
}

// A sync offset: +1.25 s, −0.50 s.
function signed(v) {
    return (v > 0 ? "+" : v < 0 ? "−" : "") + Math.abs(v).toFixed(2) + " s"
}

// Song time as 3:07.
function clock(seconds) {
    const v = Math.max(0, Number(seconds) || 0)
    const s = Math.floor(v % 60)
    return Math.floor(v / 60) + ":" + (s < 10 ? "0" : "") + s
}
