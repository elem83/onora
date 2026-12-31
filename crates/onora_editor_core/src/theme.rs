use serde_json::Value;
use std::fs;
use std::path::Path;

#[derive(Clone, Copy, Debug)]
pub struct ThemeTokens {
    pub bg_app: u32,
    pub bg_sidebar: u32,
    pub bg_panel: u32,
    pub bg_well: u32,
    pub bg_hover: u32,
    pub bg_selected: u32,
    pub border: u32,
    pub border_strong: u32,
    pub text_primary: u32,
    pub text_secondary: u32,
    pub text_muted: u32,
    pub accent: u32,
    pub danger: u32,
    pub warning: u32,
    pub success: u32,
}

impl Default for ThemeTokens {
    fn default() -> Self {
        Self {
            bg_app: 0x111112,
            bg_sidebar: 0x0a0a0b,
            bg_panel: 0x18181b,
            bg_well: 0x0c0c0d,
            bg_hover: 0x222225,
            bg_selected: 0x29292d,
            border: 0x1f1f22,
            border_strong: 0x3a3a40,
            text_primary: 0xf2f3f5,
            text_secondary: 0xb5bac1,
            text_muted: 0x80848e,
            accent: 0xdbdee1,
            danger: 0xef4444,
            warning: 0xf59e0b,
            success: 0x22c55e,
        }
    }
}

fn parse_hex_color(value: &str) -> Option<u32> {
    let stripped = value.strip_prefix('#')?;
    if stripped.len() == 6 || stripped.len() == 8 {
        let parsed = u32::from_str_radix(&stripped[..6], 16).ok()?;
        return Some(parsed);
    }
    None
}

impl ThemeTokens {
    pub fn load_from_file(path: &Path) -> Self {
        let mut tokens = Self::default();
        let Ok(raw) = fs::read_to_string(path) else {
            return tokens;
        };
        let Ok(json) = serde_json::from_str::<Value>(&raw) else {
            return tokens;
        };
        let Some(colors) = json.get("editorColors").and_then(Value::as_object) else {
            return tokens;
        };
        let pick = |key: &str, current: u32| -> u32 {
            colors
                .get(key)
                .and_then(Value::as_str)
                .and_then(parse_hex_color)
                .unwrap_or(current)
        };
        tokens.bg_app = pick("windowBg", tokens.bg_app);
        tokens.bg_sidebar = pick("childBg", tokens.bg_sidebar);
        tokens.bg_panel = pick("popupBg", tokens.bg_panel);
        tokens.bg_well = pick("frameBg", tokens.bg_well);
        tokens.bg_hover = pick("headerHovered", tokens.bg_hover);
        tokens.bg_selected = pick("headerActive", tokens.bg_selected);
        tokens.border = pick("border", tokens.border);
        tokens.text_primary = pick("text", tokens.text_primary);
        tokens.text_muted = pick("textDisabled", tokens.text_muted);
        tokens
    }
}
