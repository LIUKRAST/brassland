local theme = require("theme")

local config = os.getenv("XDG_CONFIG_HOME") or (os.getenv("HOME") .. "/.config")

hl.config({
    general = {
        float_gaps = theme.gap,
        gaps_in  = theme.gap,
        gaps_out = theme.gap,

        border_size = 0,

        layout = "dwindle"
    },

    decoration = {
        rounding = 0,
        blur = {
            enabled = false,
            xray = true,
            size = 0,
            new_optimizations = true
        },
        shadow = {
            enabled = false
        }
    }
})

hl.curve("easeOutQuint",   { type = "bezier", points = { {0.23, 1},    {0.32, 1}    } })
hl.curve("easeInOutCubic", { type = "bezier", points = { {0.65, 0.05}, {0.36, 1}    } })
hl.curve("linear",         { type = "bezier", points = { {0, 0},       {1, 1}       } })
hl.curve("almostLinear",   { type = "bezier", points = { {0.5, 0.5},   {0.75, 1}    } })
hl.curve("quick",          { type = "bezier", points = { {0.15, 0},    {0.1, 1}     } })

hl.curve("easy",           { type = "spring", mass = 1, stiffness = 238.1191, damping = 24.21279333 })

hl.animation({ leaf = "global",        enabled = true,  speed = 10,   bezier = "default" })
hl.animation({ leaf = "border",        enabled = true,  speed = 5.39, bezier = "easeOutQuint" })
hl.animation({ leaf = "windows",       enabled = true,  speed = 4.79, spring = "easy" })
hl.animation({ leaf = "windowsIn",     enabled = true,  speed = 4.1,  spring = "easy",         style = "popin 87%" })
hl.animation({ leaf = "windowsOut",    enabled = true,  speed = 1.49, bezier = "linear",       style = "popin 87%" })
hl.animation({ leaf = "fadeIn",        enabled = true,  speed = 1.73, bezier = "almostLinear" })
hl.animation({ leaf = "fadeOut",       enabled = true,  speed = 1.46, bezier = "almostLinear" })
hl.animation({ leaf = "fade",          enabled = true,  speed = 3.03, bezier = "quick" })
hl.animation({ leaf = "layers",        enabled = true,  speed = 3.81, bezier = "easeOutQuint" })
hl.animation({ leaf = "layersIn",      enabled = true,  speed = 4,    bezier = "easeOutQuint", style = "fade" })
hl.animation({ leaf = "layersOut",     enabled = true,  speed = 1.5,  bezier = "linear",       style = "fade" })
hl.animation({ leaf = "fadeLayersIn",  enabled = true,  speed = 1.79, bezier = "almostLinear" })
hl.animation({ leaf = "fadeLayersOut", enabled = true,  speed = 1.39, bezier = "almostLinear" })
hl.animation({ leaf = "workspaces",    enabled = true,  speed = 1.94, bezier = "almostLinear", style = "fade" })
hl.animation({ leaf = "workspacesIn",  enabled = true,  speed = 1.21, bezier = "almostLinear", style = "fade" })
hl.animation({ leaf = "workspacesOut", enabled = true,  speed = 1.94, bezier = "almostLinear", style = "fade" })
hl.animation({ leaf = "zoomFactor",    enabled = true,  speed = 7,    bezier = "quick" })

hl.on("hyprland.start", function()
    hl.exec_cmd("hyprpaper")
end)

local local_plugin = config .. "/hypr/plugins/brasswindows.so"
local f = io.open(local_plugin, "r")
if f then
    f:close()
    hl.plugin.load(local_plugin)
else
    hl.on("hyprland.start", function()
        hl.exec_cmd("hyprpm reload -n")
    end)
end

if hl.plugin.brasswindows then
    hl.config({
        plugin = {
            brasswindows = {
                pixel_size     = theme.gui,
                corner         = theme.corner,
                border_size    = theme.border_size,
                active_color   = theme.colors.outline_active,
                inactive_color = theme.colors.outline_inactive,

                bar_height      = theme.bar_height,
                bar_color       = theme.colors.bg,
                title_font      = theme.font,
                title_size      = theme.title_size,
                title_antialias = false,
                on_double_click = theme.on_double_click,
            },
        },
    })

    local sprites = config .. "/hypr/brass/"
    for _, b in ipairs({ "close", "minimize", "maximize" }) do
        hl.plugin.brasswindows.add_button({
            sprite   = sprites .. b .. ".png",
            hover    = sprites .. b .. "_hover.png",
            inactive = sprites .. b .. "_inactive.png",
            action   = b,
        })
    end
end

if theme.float_mode then
    hl.window_rule({
        match = { class = ".*" },
        float = true
    })
end
