.pragma library

// Use the label, not the token position. Other outcomes keep the default theme.
const yes = { ink: "#53dfb7", fill: "#184f43", hover: "#213b36", edge: "#32b990" }
const no = { ink: "#ff8899", fill: "#61313e", hover: "#422732", edge: "#ed6a80" }

function colors(label) {
    switch (label.trim().toLowerCase()) {
    case "yes": case "да": return yes
    case "no": case "нет": return no
    default: return null
    }
}

function ink(label, fallback) {
    const scheme = colors(label)
    return scheme ? scheme.ink : fallback
}
