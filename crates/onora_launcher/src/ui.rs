use gpui::{
    div, prelude::*, px, rgb, transparent_black, App, Context, FontWeight, Hsla, MouseButton,
    Render, SharedString, Window,
};
use onora_core::doctor::CheckStatus;
use onora_core::library::LibraryAsset;
use std::process::Command;

use super::{ActiveField, FabSubTab, LauncherApp, Tab};

const BG_APP: u32 = 0x111112;
const BG_SIDEBAR: u32 = 0x0a0a0b;
const BG_PANEL: u32 = 0x1e1f22;
const BG_WELL: u32 = 0x0c0c0d;
const BG_HOVER: u32 = 0x222225;
const BG_SELECTED: u32 = 0x29292d;
const BORDER: u32 = 0x1f1f22;
const BORDER_STRONG: u32 = 0x3a3a40;
const TEXT_PRIMARY: u32 = 0xf2f3f5;
const TEXT_SECONDARY: u32 = 0xb5bac1;
const TEXT_MUTED: u32 = 0x80848e;
const FOCUS: u32 = 0xdbdee1;
const BTN_PRIMARY_BG: u32 = 0xffffff;
const BTN_PRIMARY_HOVER: u32 = 0xe3e5e8;
const BTN_PRIMARY_TEXT: u32 = 0x0a0a0b;
const BTN_SECONDARY_BG: u32 = 0x2a2a2e;
const BTN_SECONDARY_HOVER: u32 = 0x3a3a40;
const ROW_ACTIVE_BG: u32 = 0x1c1c1f;

const FONT_UI: &str = "Geist";
const FONT_MONO: &str = "Geist Mono";

const TEXT_MICRO: f32 = 11.0;
const TEXT_SMALL: f32 = 12.0;
const TEXT_BODY: f32 = 13.0;
const TEXT_TITLE: f32 = 15.0;

const TOPBAR_H: f32 = 46.0;
const ROW_H: f32 = 42.0;
const LIST_ROW_H: f32 = 34.0;
const HEAD_H: f32 = 28.0;
const INPUT_H: f32 = 28.0;
const BUTTON_H: f32 = 28.0;
const NAV_H: f32 = 32.0;
const STATUS_H: f32 = 26.0;

const R_CTRL: f32 = 4.0;
const R_PANEL: f32 = 4.0;

#[derive(Clone, Copy)]
enum ButtonKind {
    Primary,
    Secondary,
    Ghost,
}

fn button_colors(kind: ButtonKind) -> (Hsla, Hsla, Hsla, Hsla, Hsla) {
    match kind {
        ButtonKind::Primary => (
            rgb(BTN_PRIMARY_BG).into(),
            rgb(BTN_PRIMARY_TEXT).into(),
            rgb(BTN_PRIMARY_BG).into(),
            rgb(BTN_PRIMARY_HOVER).into(),
            rgb(BTN_PRIMARY_HOVER).into(),
        ),
        ButtonKind::Secondary => (
            rgb(BTN_SECONDARY_BG).into(),
            rgb(TEXT_PRIMARY).into(),
            rgb(BORDER_STRONG).into(),
            rgb(BTN_SECONDARY_HOVER).into(),
            rgb(BORDER_STRONG).into(),
        ),
        ButtonKind::Ghost => (
            transparent_black(),
            rgb(TEXT_SECONDARY).into(),
            transparent_black(),
            rgb(BG_HOVER).into(),
            transparent_black(),
        ),
    }
}

fn centered_label(label: impl Into<SharedString>) -> impl IntoElement {
    div()
        .h_full()
        .flex()
        .flex_row()
        .items_center()
        .justify_center()
        .line_height(px(16.0))
        .text_center()
        .child(label.into())
}

fn button_inner(
    label: impl Into<SharedString>,
    kind: ButtonKind,
    width: Option<f32>,
    handler: impl Fn(&gpui::MouseDownEvent, &mut Window, &mut App) + 'static,
) -> gpui::Div {
    let (bg, fg, border, hover_bg, hover_border) = button_colors(kind);
    let mut el = div()
        .h(px(BUTTON_H))
        .px(px(10.0))
        .flex()
        .flex_row()
        .items_center()
        .justify_center()
        .rounded(px(R_CTRL))
        .bg(bg)
        .border_1()
        .border_color(border)
        .text_size(px(TEXT_SMALL))
        .font_weight(FontWeight::MEDIUM)
        .text_color(fg)
        .whitespace_nowrap()
        .cursor_pointer()
        .hover(move |s| s.bg(hover_bg).border_color(hover_border))
        .on_mouse_down(MouseButton::Left, handler);
    if let Some(w) = width {
        el = el.w(px(w)).px(px(0.0));
    }
    el.child(centered_label(label))
}

fn button_w(
    label: impl Into<SharedString>,
    kind: ButtonKind,
    width: f32,
    handler: impl Fn(&gpui::MouseDownEvent, &mut Window, &mut App) + 'static,
) -> impl IntoElement {
    button_inner(label, kind, Some(width), handler)
}

fn tab(
    label: &'static str,
    active: bool,
    handler: impl Fn(&gpui::MouseDownEvent, &mut Window, &mut App) + 'static,
) -> impl IntoElement {
    let bg: Hsla = if active {
        rgb(BG_SELECTED).into()
    } else {
        transparent_black()
    };
    let border: Hsla = if active {
        rgb(BORDER_STRONG).into()
    } else {
        transparent_black()
    };
    div()
        .h(px(INPUT_H))
        .min_w(px(82.0))
        .px(px(10.0))
        .flex()
        .flex_row()
        .items_center()
        .justify_center()
        .rounded(px(R_CTRL))
        .bg(bg)
        .border_1()
        .border_color(border)
        .text_size(px(TEXT_SMALL))
        .font_weight(if active {
            FontWeight::MEDIUM
        } else {
            FontWeight::NORMAL
        })
        .text_color(rgb(if active {
            TEXT_PRIMARY
        } else {
            TEXT_SECONDARY
        }))
        .whitespace_nowrap()
        .cursor_pointer()
        .hover(|s| s.bg(rgb(BG_HOVER)))
        .on_mouse_down(MouseButton::Left, handler)
        .child(centered_label(label))
}

fn pane(
    title: &'static str,
    actions: impl IntoElement,
    scroll_id: &'static str,
    body: impl IntoElement,
) -> impl IntoElement {
    div()
        .size_full()
        .flex()
        .flex_col()
        .child(
            div()
                .h(px(TOPBAR_H))
                .px(px(20.0))
                .flex()
                .flex_row()
                .items_center()
                .justify_between()
                .flex_none()
                .bg(rgb(BG_APP))
                .border_b_1()
                .border_color(rgb(BORDER))
                .child(
                    div()
                        .flex_none()
                        .h_full()
                        .flex()
                        .items_center()
                        .child(
                            div()
                                .whitespace_nowrap()
                                .text_size(px(TEXT_TITLE))
                                .font_weight(FontWeight::SEMIBOLD)
                                .text_color(rgb(TEXT_PRIMARY))
                                .child(title),
                        ),
                )
                .child(
                    div()
                        .flex_none()
                        .flex()
                        .flex_row()
                        .items_center()
                        .gap(px(6.0))
                        .child(actions),
                ),
        )
        .child(
            div()
                .id(scroll_id)
                .flex_1()
                .min_h(px(0.0))
                .overflow_y_scroll()
                .child(body),
        )
}

fn table_head() -> gpui::Div {
    div()
        .h(px(HEAD_H))
        .px(px(20.0))
        .flex()
        .flex_row()
        .items_center()
        .bg(rgb(BG_APP))
        .border_b_1()
        .border_color(rgb(BORDER))
}

fn header_cell(width: f32, label: &'static str) -> gpui::Div {
    div()
        .w(px(width))
        .flex_none()
        .text_size(px(TEXT_SMALL))
        .text_color(rgb(TEXT_MUTED))
        .whitespace_nowrap()
        .child(label)
}

fn header_cell_flex(label: &'static str) -> gpui::Div {
    div()
        .flex_1()
        .min_w(px(0.0))
        .text_size(px(TEXT_SMALL))
        .text_color(rgb(TEXT_MUTED))
        .whitespace_nowrap()
        .child(label)
}

fn mono_cell(width: f32, text: impl Into<SharedString>, color: u32) -> gpui::Div {
    div()
        .w(px(width))
        .flex_none()
        .font_family(FONT_MONO)
        .text_size(px(TEXT_MICRO))
        .text_color(rgb(color))
        .truncate()
        .child(text.into())
}

fn mono_flex(text: impl Into<SharedString>, color: u32) -> gpui::Div {
    div()
        .flex_1()
        .min_w(px(0.0))
        .font_family(FONT_MONO)
        .text_size(px(TEXT_MICRO))
        .text_color(rgb(color))
        .truncate()
        .child(text.into())
}

fn body_cell(width: f32, text: impl Into<SharedString>, color: u32) -> gpui::Div {
    div()
        .w(px(width))
        .flex_none()
        .text_size(px(TEXT_BODY))
        .text_color(rgb(color))
        .truncate()
        .child(text.into())
}

fn status_text(label: impl Into<SharedString>, color: u32) -> impl IntoElement {
    div()
        .font_family(FONT_MONO)
        .text_size(px(TEXT_MICRO))
        .text_color(rgb(color))
        .whitespace_nowrap()
        .child(label.into())
}

fn empty_state(title: &'static str, hint: &'static str) -> impl IntoElement {
    div()
        .py(px(60.0))
        .px(px(24.0))
        .flex()
        .flex_col()
        .items_center()
        .justify_center()
        .gap(px(6.0))
        .child(
            div()
                .whitespace_nowrap()
                .text_size(px(TEXT_TITLE))
                .font_weight(FontWeight::MEDIUM)
                .text_color(rgb(TEXT_PRIMARY))
                .child(title),
        )
        .child(
            div()
                .text_center()
                .text_size(px(TEXT_SMALL))
                .text_color(rgb(TEXT_SECONDARY))
                .child(hint),
        )
}

fn section_strip(label: &'static str) -> impl IntoElement {
    div()
        .h(px(32.0))
        .px(px(20.0))
        .flex()
        .flex_row()
        .items_center()
        .bg(rgb(BG_APP))
        .border_b_1()
        .border_color(rgb(BORDER))
        .child(
            div()
                .font_family(FONT_MONO)
                .text_size(px(TEXT_MICRO))
                .text_color(rgb(TEXT_MUTED))
                .child(label),
        )
}

fn sidebar_meta(label: &'static str, value: String) -> impl IntoElement {
    div()
        .flex()
        .flex_col()
        .gap(px(2.0))
        .child(
            div()
                .text_size(px(TEXT_SMALL))
                .text_color(rgb(TEXT_MUTED))
                .child(label),
        )
        .child(
            div()
                .text_size(px(TEXT_BODY))
                .text_color(rgb(TEXT_SECONDARY))
                .truncate()
                .child(value),
        )
}

impl Render for LauncherApp {
    fn render(&mut self, _window: &mut Window, cx: &mut Context<Self>) -> impl IntoElement {
        let content = match self.active_tab {
            Tab::Projects => self.render_projects_tab(cx).into_any_element(),
            Tab::Library => self.render_library_tab(cx).into_any_element(),
            Tab::Fab => self.render_fab_tab(cx).into_any_element(),
            Tab::Engine => self.render_engine_tab(cx).into_any_element(),
            Tab::Settings => self.render_settings_tab(cx).into_any_element(),
        };

        div()
            .track_focus(&self.focus_handle)
            .on_key_down(cx.listener(Self::on_key_down))
            .flex()
            .flex_row()
            .size_full()
            .bg(rgb(BG_APP))
            .font_family(FONT_UI)
            .text_size(px(TEXT_BODY))
            .text_color(rgb(TEXT_PRIMARY))
            .child(self.render_sidebar(cx))
            .child(
                div()
                    .flex_1()
                    .min_w(px(0.0))
                    .h_full()
                    .flex()
                    .flex_col()
                    .child(div().flex_1().min_h(px(0.0)).child(content))
                    .child(
                        div()
                            .h(px(STATUS_H))
                            .px(px(20.0))
                            .flex()
                            .flex_row()
                            .items_center()
                            .justify_between()
                            .flex_none()
                            .bg(rgb(BG_SIDEBAR))
                            .border_t_1()
                            .border_color(rgb(BORDER))
                            .child(
                                div()
                                    .flex_1()
                                    .min_w(px(0.0))
                                    .text_size(px(TEXT_SMALL))
                                    .text_color(rgb(if self.status_is_error {
                                        TEXT_PRIMARY
                                    } else {
                                        TEXT_SECONDARY
                                    }))
                                    .truncate()
                                    .child(self.status_message.clone()),
                            )
                            .child(
                                div()
                                    .flex_none()
                                    .font_family(FONT_MONO)
                                    .text_size(px(TEXT_MICRO))
                                    .text_color(rgb(TEXT_MUTED))
                                    .child(if self.busy { "working" } else { "" }),
                            ),
                    ),
            )
    }
}

impl LauncherApp {
    fn render_sidebar(&self, cx: &mut Context<Self>) -> impl IntoElement {
        let nav_item = |label: &'static str, tab: Tab, cx: &mut Context<Self>| {
            let active = self.active_tab == tab;
            let bg: Hsla = if active {
                rgb(BG_SELECTED).into()
            } else {
                transparent_black()
            };
            div()
                .w_full()
                .h(px(NAV_H))
                .px(px(12.0))
                .flex()
                .flex_row()
                .items_center()
                .rounded(px(R_CTRL))
                .bg(bg)
                .cursor_pointer()
                .text_size(px(TEXT_BODY))
                .font_weight(if active {
                    FontWeight::MEDIUM
                } else {
                    FontWeight::NORMAL
                })
                .text_color(rgb(if active {
                    TEXT_PRIMARY
                } else {
                    TEXT_SECONDARY
                }))
                .whitespace_nowrap()
                .hover(|s| s.bg(rgb(BG_HOVER)))
                .on_mouse_down(
                    MouseButton::Left,
                    cx.listener(move |this, _, _, cx| {
                        this.active_tab = tab;
                        this.active_field = ActiveField::None;
                        cx.notify();
                    }),
                )
                .child(label)
        };

        let active_root = self.active_project_root();
        let active_name = active_root
            .as_ref()
            .and_then(|p| p.file_name().map(|n| n.to_string_lossy().to_string()))
            .unwrap_or_else(|| "none".to_string());
        let account_label = match &self.fab_account {
            Some(a) => a
                .display_name
                .clone()
                .unwrap_or_else(|| a.account_id.clone()),
            None => "not signed in".to_string(),
        };

        div()
            .w(px(208.0))
            .flex_none()
            .h_full()
            .flex()
            .flex_col()
            .justify_between()
            .bg(rgb(BG_SIDEBAR))
            .border_r_1()
            .border_color(rgb(BORDER))
            .child(
                div()
                    .flex()
                    .flex_col()
                    .child(
                        div()
                            .h(px(64.0))
                            .px(px(16.0))
                            .flex()
                            .flex_col()
                            .justify_center()
                            .gap(px(2.0))
                            .child(
                                div()
                                    .text_size(px(16.0))
                                    .font_weight(FontWeight::SEMIBOLD)
                                    .text_color(rgb(TEXT_PRIMARY))
                                    .whitespace_nowrap()
                                    .child("Onora"),
                            )
                            .child(
                                div()
                                    .font_family(FONT_MONO)
                                    .text_size(px(TEXT_MICRO))
                                    .text_color(rgb(TEXT_MUTED))
                                    .child(format!("v{}", onora_core::ENGINE_VERSION)),
                            ),
                    )
                    .child(
                        div()
                            .px(px(8.0))
                            .pb(px(10.0))
                            .flex()
                            .flex_col()
                            .gap(px(2.0))
                            .child(nav_item("Projects", Tab::Projects, cx))
                            .child(nav_item("Asset Library", Tab::Library, cx))
                            .child(nav_item("Fab / Quixel", Tab::Fab, cx))
                            .child(nav_item("Engine & Tools", Tab::Engine, cx))
                            .child(nav_item("Settings", Tab::Settings, cx)),
                    ),
            )
            .child(
                div()
                    .p(px(14.0))
                    .border_t_1()
                    .border_color(rgb(BORDER))
                    .flex()
                    .flex_col()
                    .gap(px(12.0))
                    .child(sidebar_meta("project", active_name))
                    .child(sidebar_meta("fab", account_label)),
            )
    }

    fn render_input(
        &self,
        placeholder: &'static str,
        value: &str,
        field: ActiveField,
        cx: &mut Context<Self>,
    ) -> impl IntoElement {
        let focused = self.active_field == field;
        let display = if value.is_empty() {
            if focused {
                format!("{placeholder}|")
            } else {
                placeholder.to_string()
            }
        } else if focused {
            format!("{value}|")
        } else {
            value.to_string()
        };
        div()
            .flex_1()
            .min_w(px(120.0))
            .h(px(INPUT_H))
            .flex()
            .flex_row()
            .items_center()
            .px(px(9.0))
            .rounded(px(R_CTRL))
            .bg(rgb(if focused { BG_APP } else { BG_WELL }))
            .border_1()
            .border_color(rgb(if focused { FOCUS } else { BORDER }))
            .cursor_text()
            .overflow_x_hidden()
            .on_mouse_down(
                MouseButton::Left,
                cx.listener(move |this, _, window, cx| {
                    this.active_field = field;
                    window.focus(&this.focus_handle, cx);
                    cx.notify();
                }),
            )
            .child(
                div()
                    .flex_1()
                    .min_w(px(0.0))
                    .text_size(px(TEXT_BODY))
                    .text_color(rgb(if value.is_empty() {
                        TEXT_MUTED
                    } else {
                        TEXT_PRIMARY
                    }))
                    .truncate()
                    .child(display),
            )
    }
}

impl LauncherApp {
    fn render_projects_tab(&self, cx: &mut Context<Self>) -> impl IntoElement {
        let template_label = if self.new_project_template == "empty" {
            "Template: Empty"
        } else {
            "Template: Book of the Dead"
        };
        let active_path = self.settings.active_project.clone();

        let mut body = div().flex().flex_col();
        body = body.child(
            div()
                .px(px(20.0))
                .py(px(10.0))
                .flex()
                .flex_row()
                .items_center()
                .gap(px(8.0))
                .flex_none()
                .bg(rgb(BG_APP))
                .border_b_1()
                .border_color(rgb(BORDER))
                .child(
                    div()
                        .flex_none()
                        .text_size(px(TEXT_SMALL))
                        .text_color(rgb(TEXT_MUTED))
                        .whitespace_nowrap()
                        .child("New project"),
                )
                .child(
                    div().w(px(240.0)).flex_none().child(self.render_input(
                        "Project name",
                        &self.new_project_name,
                        ActiveField::NewProjectName,
                        cx,
                    )),
                )
                .child(button_w(
                    template_label,
                    ButtonKind::Secondary,
                    184.0,
                    cx.listener(|this, _, _, cx| {
                        this.new_project_template = if this.new_project_template == "empty" {
                            "book-of-dead"
                        } else {
                            "empty"
                        };
                        cx.notify();
                    }),
                ))
                .child(button_w(
                    "Create",
                    ButtonKind::Primary,
                    84.0,
                    cx.listener(|this, _, _, cx| {
                        this.create_project();
                        cx.notify();
                    }),
                )),
        );

        body = body.child(
            table_head()
                .child(header_cell_flex("Project"))
                .child(header_cell(76.0, "Health"))
                .child(header_cell(64.0, "Scenes"))
                .child(header_cell(64.0, "Assets"))
                .child(header_cell(84.0, "Size"))
                .child(header_cell(348.0, "")),
        );

        if self.projects.is_empty() {
            body = body.child(empty_state(
                "No projects yet",
                "Create a project above to get started.",
            ));
        } else {
            let mut rows = div().flex().flex_col();
            for proj in &self.projects {
                let path_open = proj.path.clone();
                let path_run = proj.path.clone();
                let path_cook = proj.path.clone();
                let path_folder = proj.path.clone();
                let path_active = proj.path.clone();
                let path_remove = proj.path.clone();
                let is_active = active_path.as_deref() == Some(proj.path.as_str());
                let health_color = match proj.health {
                    "ok" => TEXT_MUTED,
                    "warn" => TEXT_SECONDARY,
                    _ => TEXT_PRIMARY,
                };
                let row_bg: Hsla = if is_active {
                    rgb(ROW_ACTIVE_BG).into()
                } else {
                    transparent_black()
                };
                let bar: Hsla = if is_active {
                    rgb(FOCUS).into()
                } else {
                    transparent_black()
                };
                let row = div()
                    .h(px(ROW_H))
                    .flex()
                    .flex_row()
                    .items_center()
                    .flex_none()
                    .bg(row_bg)
                    .border_b_1()
                    .border_color(rgb(BORDER))
                    .hover(|s| s.bg(rgb(BG_HOVER)))
                    .child(div().w(px(2.0)).h_full().flex_none().bg(bar))
                    .child(
                        div()
                            .flex_1()
                            .min_w(px(0.0))
                            .h_full()
                            .px(px(18.0))
                            .flex()
                            .flex_row()
                            .items_center()
                            .cursor_pointer()
                            .on_mouse_down(
                                MouseButton::Left,
                                cx.listener(move |this, _, _, cx| {
                                    this.set_active_project(&path_active);
                                    cx.notify();
                                }),
                            )
                            .child(
                                div()
                                    .flex_1()
                                    .min_w(px(0.0))
                                    .flex()
                                    .flex_col()
                                    .gap(px(1.0))
                                    .child(
                                        div()
                                            .text_size(px(TEXT_BODY))
                                            .font_weight(if is_active {
                                                FontWeight::SEMIBOLD
                                            } else {
                                                FontWeight::MEDIUM
                                            })
                                            .text_color(rgb(TEXT_PRIMARY))
                                            .truncate()
                                            .child(proj.name.clone()),
                                    )
                                    .child(
                                        div()
                                            .font_family(FONT_MONO)
                                            .text_size(px(TEXT_MICRO))
                                            .text_color(rgb(TEXT_MUTED))
                                            .truncate()
                                            .child(proj.path.clone()),
                                    ),
                            )
                            .child(
                                div()
                                    .w(px(76.0))
                                    .flex_none()
                                    .child(status_text(proj.health, health_color)),
                            )
                            .child(mono_cell(
                                64.0,
                                proj.scene_count.to_string(),
                                TEXT_SECONDARY,
                            ))
                            .child(mono_cell(
                                64.0,
                                proj.asset_count.to_string(),
                                TEXT_SECONDARY,
                            ))
                            .child(mono_cell(
                                84.0,
                                super::fmt_bytes(proj.source_bytes + proj.cache_bytes),
                                TEXT_SECONDARY,
                            ))
                            .child(
                                div()
                                    .w(px(348.0))
                                    .flex_none()
                                    .flex()
                                    .flex_row()
                                    .items_center()
                                    .justify_end()
                                    .gap(px(4.0))
                                    .child(button_w(
                                        "Open",
                                        ButtonKind::Primary,
                                        64.0,
                                        cx.listener(move |this, _, _, cx| {
                                            this.launch_editor(&path_open);
                                            cx.notify();
                                        }),
                                    ))
                                    .child(button_w(
                                        "Run",
                                        ButtonKind::Secondary,
                                        64.0,
                                        cx.listener(move |this, _, _, cx| {
                                            this.run_game(&path_run);
                                            cx.notify();
                                        }),
                                    ))
                                    .child(button_w(
                                        "Cook",
                                        ButtonKind::Ghost,
                                        64.0,
                                        cx.listener(move |this, _, _, cx| {
                                            this.cook_project(path_cook.clone());
                                            cx.notify();
                                        }),
                                    ))
                                    .child(button_w(
                                        "Folder",
                                        ButtonKind::Ghost,
                                        64.0,
                                        cx.listener(move |this, _, _, cx| {
                                            this.open_folder(&path_folder);
                                            cx.notify();
                                        }),
                                    ))
                                    .child(button_w(
                                        "Remove",
                                        ButtonKind::Ghost,
                                        64.0,
                                        cx.listener(move |this, _, _, cx| {
                                            this.remove_project(&path_remove);
                                            cx.notify();
                                        }),
                                    )),
                            ),
                    );
                rows = rows.child(row);
            }
            body = body.child(rows);
        }

        pane(
            "Projects",
            div().flex().flex_row().items_center().gap(px(6.0)).child(button_w(
                "Refresh",
                ButtonKind::Secondary,
                78.0,
                cx.listener(|this, _, _, cx| {
                    this.refresh_projects();
                    cx.notify();
                }),
            )),
            "projects-scroll",
            body,
        )
    }
}

impl LauncherApp {
    fn render_library_tab(&self, cx: &mut Context<Self>) -> impl IntoElement {
        let active_name = self
            .active_project_root()
            .and_then(|p| p.file_name().map(|n| n.to_string_lossy().to_string()))
            .unwrap_or_else(|| "none".to_string());
        let mut body = div().flex().flex_col();

        body = body.child(
            div()
                .px(px(20.0))
                .py(px(10.0))
                .flex()
                .flex_row()
                .items_center()
                .gap(px(8.0))
                .flex_none()
                .bg(rgb(BG_APP))
                .border_b_1()
                .border_color(rgb(BORDER))
                .child(
                    div()
                        .flex_none()
                        .text_size(px(TEXT_SMALL))
                        .text_color(rgb(TEXT_MUTED))
                        .whitespace_nowrap()
                        .child("Add folder"),
                )
                .child(div().w(px(360.0)).flex_none().child(self.render_input(
                    "Path to a folder of assets (FL-style library root)",
                    &self.library_path_draft,
                    ActiveField::LibraryPath,
                    cx,
                )))
                .child(button_w(
                    "Add Path",
                    ButtonKind::Primary,
                    84.0,
                    cx.listener(|this, _, _, cx| {
                        this.add_library_path();
                        cx.notify();
                    }),
                ))
                .child(button_w(
                    "Refresh",
                    ButtonKind::Secondary,
                    78.0,
                    cx.listener(|this, _, _, cx| {
                        this.refresh_library();
                        cx.notify();
                    }),
                )),
        );

        body = body.child(
            div()
                .px(px(20.0))
                .py(px(8.0))
                .flex()
                .flex_row()
                .items_center()
                .gap(px(8.0))
                .border_b_1()
                .border_color(rgb(BORDER))
                .child(
                    div()
                        .flex_none()
                        .text_size(px(TEXT_SMALL))
                        .text_color(rgb(TEXT_MUTED))
                        .child("Import to"),
                )
                .child(div().w(px(180.0)).flex_none().child(self.render_input(
                    "Collection",
                    &self.library_collection,
                    ActiveField::LibraryCollection,
                    cx,
                )))
                .child(div().w(px(260.0)).flex_none().child(self.render_input(
                    "Tags (comma separated)",
                    &self.library_tags,
                    ActiveField::LibraryTags,
                    cx,
                ))),
        );

        let mut roots_row = div()
            .px(px(20.0))
            .py(px(8.0))
            .flex()
            .flex_row()
            .flex_wrap()
            .items_center()
            .gap(px(6.0))
            .border_b_1()
            .border_color(rgb(BORDER))
            .child(
                div()
                    .text_size(px(TEXT_SMALL))
                    .text_color(rgb(TEXT_MUTED))
                    .child("Roots:"),
            );
        for root in &self.library_roots {
            let root_label = root.display().to_string();
            let removable = self.settings.library_dirs.iter().any(|p| p == &root_label);
            let path_to_remove = root_label.clone();
            let mut chip = div()
                .h(px(24.0))
                .px(px(8.0))
                .flex()
                .flex_row()
                .items_center()
                .gap(px(6.0))
                .rounded(px(R_CTRL))
                .bg(rgb(BG_WELL))
                .border_1()
                .border_color(rgb(BORDER))
                .font_family(FONT_MONO)
                .text_size(px(TEXT_MICRO))
                .text_color(rgb(if root.exists() { TEXT_SECONDARY } else { TEXT_MUTED }))
                .child(root_label.clone());
            if removable {
                chip = chip.child(button_w(
                    "x",
                    ButtonKind::Ghost,
                    20.0,
                    cx.listener(move |this, _, _, cx| {
                        this.remove_library_path(&path_to_remove);
                        cx.notify();
                    }),
                ));
            }
            roots_row = roots_row.child(chip);
        }
        body = body.child(roots_row);

        let mut filters = div()
            .px(px(20.0))
            .py(px(8.0))
            .flex()
            .flex_row()
            .items_center()
            .gap(px(4.0))
            .border_b_1()
            .border_color(rgb(BORDER))
            .child(
                div().w(px(240.0)).flex_none().child(self.render_input(
                    "Filter library assets...",
                    &self.library_query,
                    ActiveField::LibraryQuery,
                    cx,
                )),
            )
            .child(button_w(
                "Search",
                ButtonKind::Secondary,
                68.0,
                cx.listener(|this, _, _, cx| {
                    this.refresh_library();
                    cx.notify();
                }),
            ));
        for (kind, label) in [
            ("", "All"),
            ("mesh", "Meshes"),
            ("texture", "Textures"),
            ("material", "Materials"),
            ("scene", "Scenes"),
        ] {
            let selected = self.library_type == kind;
            let kind_owned = kind.to_string();
            if selected {
                filters = filters.child(
                    div()
                        .h(px(BUTTON_H))
                        .px(px(8.0))
                        .flex()
                        .items_center()
                        .rounded(px(R_CTRL))
                        .bg(rgb(BTN_PRIMARY_BG))
                        .text_size(px(TEXT_SMALL))
                        .text_color(rgb(BTN_PRIMARY_TEXT))
                        .cursor_pointer()
                        .on_mouse_down(
                            MouseButton::Left,
                            cx.listener(move |this, _, _, cx| {
                                this.library_type = kind_owned.clone();
                                this.refresh_library();
                                cx.notify();
                            }),
                        )
                        .child(label),
                );
            } else {
                filters = filters.child(button_w(
                    label,
                    ButtonKind::Ghost,
                    72.0,
                    cx.listener(move |this, _, _, cx| {
                        this.library_type = kind_owned.clone();
                        this.refresh_library();
                        cx.notify();
                    }),
                ));
            }
        }
        body = body.child(filters);

        body = body.child(
            table_head()
                .child(header_cell_flex("Asset"))
                .child(header_cell(92.0, "Type"))
                .child(header_cell(150.0, "Info"))
                .child(header_cell(220.0, "Source folder"))
                .child(header_cell(84.0, "Size"))
                .child(header_cell(96.0, "")),
        );

        if self.library_assets.is_empty() {
            body = body.child(empty_state(
                "No library assets found",
                "Drop supported files into a root above, or add a folder of assets.",
            ));
        } else {
            let mut rows = div().flex().flex_col();
            for asset in &self.library_assets {
                let asset_clone: LibraryAsset = asset.clone();
                let row = div()
                    .h(px(ROW_H))
                    .flex()
                    .flex_row()
                    .items_center()
                    .flex_none()
                    .border_b_1()
                    .border_color(rgb(BORDER))
                    .hover(|s| s.bg(rgb(BG_HOVER)))
                    .child(
                        div()
                            .flex_1()
                            .min_w(px(0.0))
                            .px(px(18.0))
                            .flex()
                            .flex_col()
                            .gap(px(1.0))
                            .child(
                                div()
                                    .text_size(px(TEXT_BODY))
                                    .font_weight(FontWeight::MEDIUM)
                                    .text_color(rgb(TEXT_PRIMARY))
                                    .truncate()
                                    .child(asset.name.clone()),
                            )
                            .child(
                                div()
                                    .font_family(FONT_MONO)
                                    .text_size(px(TEXT_MICRO))
                                    .text_color(rgb(TEXT_MUTED))
                                    .truncate()
                                    .child(asset.path.clone()),
                            ),
                    )
                    .child(status_text(asset.asset_type.clone(), TEXT_SECONDARY))
                    .child(mono_cell(150.0, asset.metadata.clone(), TEXT_MUTED))
                    .child(
                        div()
                            .w(px(220.0))
                            .flex_none()
                            .font_family(FONT_MONO)
                            .text_size(px(TEXT_MICRO))
                            .text_color(rgb(TEXT_MUTED))
                            .truncate()
                            .child(asset.root.clone()),
                    )
                    .child(mono_cell(
                        84.0,
                        super::fmt_bytes(asset.size_bytes),
                        TEXT_SECONDARY,
                    ))
                    .child(
                        div()
                            .w(px(96.0))
                            .flex_none()
                            .flex()
                            .justify_end()
                            .pr(px(14.0))
                            .child(button_w(
                                "Import",
                                ButtonKind::Primary,
                                72.0,
                                cx.listener(move |this, _, _, cx| {
                                    this.import_library_asset(&asset_clone);
                                    cx.notify();
                                }),
                            )),
                    );
                rows = rows.child(row);
            }
            body = body.child(rows);
        }

        pane(
            "Asset Library",
            div()
                .flex()
                .flex_row()
                .items_center()
                .gap(px(8.0))
                .child(status_text(format!("project: {active_name}"), TEXT_MUTED)),
            "library-scroll",
            body,
        )
    }

    fn render_fab_tab(&self, cx: &mut Context<Self>) -> impl IntoElement {
        let lower_q = self.fab_query.to_lowercase();
        let is_catalog = self.fab_sub_tab == FabSubTab::Catalog;

        let account_strip = if let Some(acc) = &self.fab_account {
            let name = acc
                .display_name
                .clone()
                .unwrap_or_else(|| acc.account_id.clone());
            div()
                .px(px(20.0))
                .py(px(10.0))
                .flex()
                .flex_row()
                .items_center()
                .justify_between()
                .flex_none()
                .bg(rgb(BG_APP))
                .border_b_1()
                .border_color(rgb(BORDER))
                .child(
                    div()
                        .flex()
                        .flex_row()
                        .items_center()
                        .gap(px(6.0))
                        .child(
                            div()
                                .text_size(px(TEXT_SMALL))
                                .text_color(rgb(TEXT_MUTED))
                                .whitespace_nowrap()
                                .child("Signed in as"),
                        )
                        .child(
                            div()
                                .text_size(px(TEXT_BODY))
                                .font_weight(FontWeight::MEDIUM)
                                .text_color(rgb(TEXT_PRIMARY))
                                .truncate()
                                .child(name),
                        ),
                )
                .child(button_w(
                    "Sign out",
                    ButtonKind::Ghost,
                    78.0,
                    cx.listener(|this, _, _, cx| {
                        let _ = onora_fab::logout(&this.paths);
                        this.fab_account = None;
                        this.fab_library.clear();
                        this.set_status("Logged out from Fab.", false);
                        cx.notify();
                    }),
                ))
        } else {
            div()
                .px(px(20.0))
                .py(px(10.0))
                .flex()
                .flex_row()
                .items_center()
                .gap(px(8.0))
                .flex_none()
                .bg(rgb(BG_APP))
                .border_b_1()
                .border_color(rgb(BORDER))
                .child(
                    div()
                        .flex_none()
                        .text_size(px(TEXT_SMALL))
                        .text_color(rgb(TEXT_MUTED))
                        .whitespace_nowrap()
                        .child("Not signed in"),
                )
                .child(button_w(
                    "Open login page",
                    ButtonKind::Secondary,
                    136.0,
                    cx.listener(|this, _, _, cx| {
                        let _ = Command::new("xdg-open")
                            .arg(onora_fab::EPIC_AUTH_REDIRECT_URL)
                            .spawn();
                        this.set_status("Opened Epic/Fab login page in your browser.", false);
                        cx.notify();
                    }),
                ))
                .child(self.render_input(
                    "Authorization code",
                    &self.fab_code,
                    ActiveField::FabCode,
                    cx,
                ))
                .child(button_w(
                    "Sign in",
                    ButtonKind::Primary,
                    72.0,
                    cx.listener(|this, _, _, cx| {
                        this.submit_fab_login();
                        cx.notify();
                    }),
                ))
        };

        let search_placeholder = if is_catalog {
            "Search Fab catalog"
        } else {
            "Filter library"
        };
        let mut controls = div()
            .flex_1()
            .flex()
            .flex_row()
            .items_center()
            .gap(px(6.0))
            .child(self.render_input(
                search_placeholder,
                &self.fab_query,
                ActiveField::FabQuery,
                cx,
            ));
        if is_catalog {
            controls = controls.child(button_w(
                SharedString::from(if self.fab_free_only {
                    "Free only"
                } else {
                    "Include paid"
                }),
                ButtonKind::Secondary,
                104.0,
                cx.listener(|this, _, _, cx| {
                    this.fab_free_only = !this.fab_free_only;
                    cx.notify();
                }),
            ));
            controls = controls.child(button_w(
                "Search",
                ButtonKind::Primary,
                78.0,
                cx.listener(|this, _, _, cx| {
                    this.fab_sub_tab = FabSubTab::Catalog;
                    this.search_fab_catalog();
                    cx.notify();
                }),
            ));
        } else {
            controls = controls.child(button_w(
                "Refresh",
                ButtonKind::Secondary,
                78.0,
                cx.listener(|this, _, _, cx| {
                    this.fab_sub_tab = FabSubTab::Library;
                    this.refresh_fab_library();
                    cx.notify();
                }),
            ));
        }

        let toolbar = div()
            .px(px(20.0))
            .py(px(8.0))
            .flex()
            .flex_row()
            .items_center()
            .gap(px(6.0))
            .flex_none()
            .bg(rgb(BG_APP))
            .border_b_1()
            .border_color(rgb(BORDER))
            .child(tab(
                "Library",
                !is_catalog,
                cx.listener(|this, _, _, cx| {
                    this.fab_sub_tab = FabSubTab::Library;
                    cx.notify();
                }),
            ))
            .child(tab(
                "Catalog",
                is_catalog,
                cx.listener(|this, _, _, cx| {
                    this.fab_sub_tab = FabSubTab::Catalog;
                    cx.notify();
                }),
            ))
            .child(div().w(px(1.0)).h(px(18.0)).flex_none().bg(rgb(BORDER)))
            .child(controls);

        let mut body = div().flex().flex_col().child(account_strip).child(toolbar);

        match self.fab_sub_tab {
            FabSubTab::Library => {
                body = body.child(
                    table_head()
                        .child(header_cell_flex("Asset"))
                        .child(header_cell(260.0, "Namespace / ID"))
                        .child(header_cell(100.0, "")),
                );
                let filtered: Vec<_> = self
                    .fab_library
                    .iter()
                    .filter(|i| {
                        lower_q.is_empty()
                            || i.title.to_lowercase().contains(&lower_q)
                            || i.id.to_lowercase().contains(&lower_q)
                    })
                    .collect();
                if filtered.is_empty() {
                    body = body.child(if self.fab_library.is_empty() {
                        empty_state(
                            "No library items",
                            "Sign in and refresh to see owned assets.",
                        )
                        .into_any_element()
                    } else {
                        empty_state(
                            "No matches",
                            "Nothing in your library matches this filter.",
                        )
                        .into_any_element()
                    });
                } else {
                    let mut rows = div().flex().flex_col();
                    for item in filtered.into_iter().take(40) {
                        let id = item.id.clone();
                        let title = item.title.clone();
                        let row = div()
                            .h(px(LIST_ROW_H))
                            .px(px(20.0))
                            .flex()
                            .flex_row()
                            .items_center()
                            .flex_none()
                            .border_b_1()
                            .border_color(rgb(BORDER))
                            .hover(|s| s.bg(rgb(BG_HOVER)))
                            .child(
                                div()
                                    .flex_1()
                                    .min_w(px(0.0))
                                    .text_size(px(TEXT_BODY))
                                    .font_weight(FontWeight::MEDIUM)
                                    .text_color(rgb(TEXT_PRIMARY))
                                    .truncate()
                                    .child(item.title.clone()),
                            )
                            .child(mono_cell(
                                260.0,
                                format!("{}/{}", item.namespace, item.id),
                                TEXT_MUTED,
                            ))
                            .child(
                                div()
                                    .w(px(100.0))
                                    .flex_none()
                                    .flex()
                                    .flex_row()
                                    .justify_end()
                                    .child(button_w(
                                        "Install",
                                        ButtonKind::Secondary,
                                        76.0,
                                        cx.listener(move |this, _, _, cx| {
                                            this.install_fab_item(id.clone(), title.clone());
                                            cx.notify();
                                        }),
                                    )),
                            );
                        rows = rows.child(row);
                    }
                    body = body.child(rows);
                }
            }
            FabSubTab::Catalog => {
                body = body.child(
                    table_head()
                        .child(header_cell_flex("Asset"))
                        .child(header_cell(220.0, "Category / Seller"))
                        .child(header_cell(64.0, "Price"))
                        .child(header_cell(170.0, "")),
                );
                if self.fab_catalog.is_empty() {
                    body = body.child(empty_state(
                        "Search the Fab catalog",
                        "Try a term like moss, rock or forest.",
                    ));
                } else {
                    let mut rows = div().flex().flex_col();
                    for item in self.fab_catalog.iter().take(40) {
                        let uid_claim = item.uid.clone();
                        let uid_inst = item.uid.clone();
                        let title_inst = item.title.clone();
                        let mut actions = div()
                            .w(px(170.0))
                            .flex_none()
                            .flex()
                            .flex_row()
                            .items_center()
                            .justify_end()
                            .gap(px(4.0));
                        if item.is_free {
                            actions = actions.child(button_w(
                                "Claim",
                                ButtonKind::Ghost,
                                64.0,
                                cx.listener(move |this, _, _, cx| {
                                    this.claim_fab_item(uid_claim.clone());
                                    cx.notify();
                                }),
                            ));
                        }
                        actions = actions.child(button_w(
                            "Install",
                            ButtonKind::Secondary,
                            76.0,
                            cx.listener(move |this, _, _, cx| {
                                this.install_fab_item(uid_inst.clone(), title_inst.clone());
                                cx.notify();
                            }),
                        ));
                        let row = div()
                            .h(px(LIST_ROW_H))
                            .px(px(20.0))
                            .flex()
                            .flex_row()
                            .items_center()
                            .flex_none()
                            .border_b_1()
                            .border_color(rgb(BORDER))
                            .hover(|s| s.bg(rgb(BG_HOVER)))
                            .child(
                                div()
                                    .flex_1()
                                    .min_w(px(0.0))
                                    .text_size(px(TEXT_BODY))
                                    .font_weight(FontWeight::MEDIUM)
                                    .text_color(rgb(TEXT_PRIMARY))
                                    .truncate()
                                    .child(item.title.clone()),
                            )
                            .child(mono_cell(
                                220.0,
                                format!(
                                    "{} / {}",
                                    item.category.as_deref().unwrap_or("asset"),
                                    item.seller.as_deref().unwrap_or("fab")
                                ),
                                TEXT_MUTED,
                            ))
                            .child(mono_cell(
                                64.0,
                                if item.is_free { "free" } else { "paid" },
                                if item.is_free {
                                    TEXT_PRIMARY
                                } else {
                                    TEXT_MUTED
                                },
                            ))
                            .child(actions);
                        rows = rows.child(row);
                    }
                    body = body.child(rows);
                }
            }
        }

        let target_label = self
            .active_project_root()
            .and_then(|p| p.file_name().map(|n| n.to_string_lossy().to_string()))
            .map(|n| format!("target: {n}"))
            .unwrap_or_else(|| "no active project".to_string());

        pane(
            "Fab / Quixel",
            div()
                .font_family(FONT_MONO)
                .text_size(px(TEXT_MICRO))
                .text_color(rgb(TEXT_MUTED))
                .whitespace_nowrap()
                .child(target_label),
            "fab-scroll",
            body,
        )
    }
}

impl LauncherApp {
    fn render_engine_tab(&self, cx: &mut Context<Self>) -> impl IntoElement {
        let mut tool_rows = div().flex().flex_col();
        for t in &self.tools {
            let found = t.path.is_some();
            let path_text = t
                .path
                .as_ref()
                .map(|p| p.display().to_string())
                .unwrap_or_else(|| "-".to_string());
            let src = t.source.clone().unwrap_or_else(|| "-".to_string());
            tool_rows = tool_rows.child(
                div()
                    .h(px(LIST_ROW_H))
                    .px(px(20.0))
                    .flex()
                    .flex_row()
                    .items_center()
                    .flex_none()
                    .border_b_1()
                    .border_color(rgb(BORDER))
                    .hover(|s| s.bg(rgb(BG_HOVER)))
                    .child(
                        body_cell(170.0, t.name.clone(), TEXT_PRIMARY)
                            .font_weight(FontWeight::MEDIUM),
                    )
                    .child(
                        div().w(px(90.0)).flex_none().child(status_text(
                            if found { "ok" } else { "missing" },
                            if found { TEXT_MUTED } else { TEXT_PRIMARY },
                        )),
                    )
                    .child(mono_cell(90.0, src, TEXT_MUTED))
                    .child(mono_flex(path_text, TEXT_MUTED)),
            );
        }

        let diagnostics = if let Some(report) = &self.doctor_report {
            let mut list = div().flex().flex_col();
            for c in &report.checks {
                let (tag, col) = match c.status {
                    CheckStatus::Ok => ("ok", TEXT_MUTED),
                    CheckStatus::Warn => ("warn", TEXT_SECONDARY),
                    CheckStatus::Error => ("error", TEXT_PRIMARY),
                };
                let message = if c.fixed {
                    format!("{} (fixed)", c.message)
                } else {
                    c.message.clone()
                };
                list = list.child(
                    div()
                        .py(px(8.0))
                        .px(px(20.0))
                        .flex()
                        .flex_row()
                        .items_center()
                        .flex_none()
                        .border_b_1()
                        .border_color(rgb(BORDER))
                        .child(mono_cell(220.0, c.id.clone(), TEXT_SECONDARY))
                        .child(
                            div()
                                .w(px(74.0))
                                .flex_none()
                                .child(status_text(tag, col)),
                        )
                        .child(
                            div()
                                .flex_1()
                                .min_w(px(0.0))
                                .text_size(px(TEXT_SMALL))
                                .text_color(rgb(TEXT_SECONDARY))
                                .truncate()
                                .child(message),
                        ),
                );
            }
            list.into_any_element()
        } else {
            div()
                .px(px(20.0))
                .py(px(16.0))
                .font_family(FONT_MONO)
                .text_size(px(TEXT_MICRO))
                .text_color(rgb(TEXT_MUTED))
                .child("no diagnostics yet, run doctor")
                .into_any_element()
        };

        let body = div()
            .flex()
            .flex_col()
            .child(section_strip("toolchain"))
            .child(
                table_head()
                    .child(header_cell(170.0, "Tool"))
                    .child(header_cell(90.0, "Status"))
                    .child(header_cell(90.0, "Source"))
                    .child(header_cell_flex("Path")),
            )
            .child(tool_rows)
            .child(section_strip("diagnostics"))
            .child(
                table_head()
                    .child(header_cell(220.0, "Check"))
                    .child(header_cell(74.0, "Result"))
                    .child(header_cell_flex("Message")),
            )
            .child(diagnostics);

        pane(
            "Engine & Tools",
            div()
                .flex()
                .flex_row()
                .items_center()
                .gap(px(6.0))
                .child(button_w(
                    "Run doctor",
                    ButtonKind::Secondary,
                    96.0,
                    cx.listener(|this, _, _, cx| {
                        this.run_doctor(false);
                        cx.notify();
                    }),
                ))
                .child(button_w(
                    "Fix issues",
                    ButtonKind::Primary,
                    88.0,
                    cx.listener(|this, _, _, cx| {
                        this.run_doctor(true);
                        cx.notify();
                    }),
                )),
            "engine-scroll",
            body,
        )
    }

    fn render_settings_tab(&self, cx: &mut Context<Self>) -> impl IntoElement {
        let keys = [
            "engine_version",
            "default_template",
            "default_projects_dir",
            "editor_binary",
            "runner_binary",
            "cooker_binary",
            "blender_binary",
            "max_texture_size",
            "prune_days",
        ];

        let mut list = div().flex().flex_col();
        for key in keys {
            let selected = self.selected_setting_key == key;
            let (label, _) = setting_meta(key);
            let key_owned = key.to_string();
            let row_bg: Hsla = if selected {
                rgb(BG_SELECTED).into()
            } else {
                transparent_black()
            };
            let bar: Hsla = if selected {
                rgb(FOCUS).into()
            } else {
                transparent_black()
            };
            list = list.child(
                div()
                    .h(px(LIST_ROW_H))
                    .flex()
                    .flex_row()
                    .items_center()
                    .flex_none()
                    .bg(row_bg)
                    .cursor_pointer()
                    .hover(|s| s.bg(rgb(BG_HOVER)))
                    .on_mouse_down(
                        MouseButton::Left,
                        cx.listener(move |this, _, _, cx| {
                            this.selected_setting_key = key_owned.clone();
                            this.sync_setting_draft();
                            cx.notify();
                        }),
                    )
                    .child(div().w(px(2.0)).h_full().flex_none().bg(bar))
                    .child(
                        div()
                            .h_full()
                            .pl(px(12.0))
                            .flex()
                            .items_center()
                            .text_size(px(TEXT_BODY))
                            .font_weight(if selected {
                                FontWeight::MEDIUM
                            } else {
                                FontWeight::NORMAL
                            })
                            .text_color(rgb(if selected {
                                TEXT_PRIMARY
                            } else {
                                TEXT_SECONDARY
                            }))
                            .whitespace_nowrap()
                            .child(label),
                    ),
            );
        }

        let selected_key = self.selected_setting_key.clone();
        let (sel_label, sel_desc) = setting_meta(&selected_key);

        let body = div()
            .size_full()
            .flex()
            .flex_row()
            .child(
                div()
                    .w(px(252.0))
                    .flex_none()
                    .h_full()
                    .flex()
                    .flex_col()
                    .bg(rgb(BG_SIDEBAR))
                    .border_r_1()
                    .border_color(rgb(BORDER))
                    .child(
                        div()
                            .px(px(14.0))
                            .py(px(10.0))
                            .flex()
                            .flex_none()
                            .border_b_1()
                            .border_color(rgb(BORDER))
                            .text_size(px(TEXT_SMALL))
                            .text_color(rgb(TEXT_MUTED))
                            .whitespace_nowrap()
                            .child("Preferences"),
                    )
                    .child(list),
            )
            .child(
                div().flex_1().min_w(px(0.0)).p(px(24.0)).child(
                    div()
                        .w(px(580.0))
                        .rounded(px(R_PANEL))
                        .bg(rgb(BG_PANEL))
                        .border_1()
                        .border_color(rgb(BORDER))
                        .p(px(20.0))
                        .flex()
                        .flex_col()
                        .gap(px(14.0))
                        .child(
                            div()
                                .flex()
                                .flex_col()
                                .gap(px(2.0))
                                .child(
                                    div()
                                        .text_size(px(TEXT_TITLE))
                                        .font_weight(FontWeight::SEMIBOLD)
                                        .text_color(rgb(TEXT_PRIMARY))
                                        .whitespace_nowrap()
                                        .child(sel_label),
                                )
                                .child(
                                    div()
                                        .font_family(FONT_MONO)
                                        .text_size(px(TEXT_MICRO))
                                        .text_color(rgb(TEXT_MUTED))
                                        .child(selected_key.clone()),
                                ),
                        )
                        .child(
                            div()
                                .text_size(px(TEXT_SMALL))
                                .text_color(rgb(TEXT_SECONDARY))
                                .child(sel_desc),
                        )
                        .child(div().h(px(1.0)).w_full().bg(rgb(BORDER)))
                        .child(
                            div()
                                .flex()
                                .flex_row()
                                .items_center()
                                .gap(px(10.0))
                                .child(
                                    div()
                                        .w(px(52.0))
                                        .flex_none()
                                        .text_size(px(TEXT_SMALL))
                                        .text_color(rgb(TEXT_MUTED))
                                        .whitespace_nowrap()
                                        .child("Value"),
                                )
                                .child(self.render_input(
                                    "Leave empty to clear",
                                    &self.setting_value_draft,
                                    ActiveField::SettingValue,
                                    cx,
                                ))
                                .child(button_w(
                                    "Save",
                                    ButtonKind::Primary,
                                    64.0,
                                    cx.listener(|this, _, _, cx| {
                                        this.save_selected_setting();
                                        cx.notify();
                                    }),
                                )),
                        )
                        .child(
                            div()
                                .text_size(px(TEXT_SMALL))
                                .text_color(rgb(TEXT_MUTED))
                                .child("Enter saves while focused"),
                        ),
                ),
            );

        pane(
            "Settings",
            div()
                .font_family(FONT_MONO)
                .text_size(px(TEXT_MICRO))
                .text_color(rgb(TEXT_MUTED))
                .whitespace_nowrap()
                .child("onora config"),
            "settings-scroll",
            body,
        )
    }
}

fn setting_meta(key: &str) -> (&'static str, &'static str) {
    match key {
        "engine_version" => ("Engine version", "Version reported by the Onora toolchain."),
        "default_template" => (
            "Default project template",
            "Template used when creating new projects.",
        ),
        "default_projects_dir" => (
            "Projects directory",
            "Folder where new projects are created on disk.",
        ),
        "editor_binary" => ("Editor binary", "Override the path to onora_editor."),
        "runner_binary" => (
            "Runner binary",
            "Override the path to sandbox_game or onora_player.",
        ),
        "cooker_binary" => ("Cooker binary", "Override the path to onora_cook."),
        "blender_binary" => ("Blender binary", "Path to Blender used for asset baking."),
        "max_texture_size" => (
            "Max texture size",
            "Maximum texture dimension for imported assets.",
        ),
        "prune_days" => (
            "Prune after (days)",
            "Days before unused cache entries are pruned.",
        ),
        _ => ("Setting", "Configuration value."),
    }
}
