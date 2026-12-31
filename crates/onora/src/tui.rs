use crate::format::format_bytes;
use crossterm::event::{self, Event, KeyCode, KeyEvent, KeyEventKind};
use crossterm::execute;
use crossterm::terminal::{
    disable_raw_mode, enable_raw_mode, EnterAlternateScreen, LeaveAlternateScreen,
};
use onora_core::doctor::{self, CheckStatus, DoctorReport};
use onora_core::errors::OnoraError;
use onora_core::settings::UserSettings;
use onora_core::{project, toolchain, ProjectSummary, Result, TemplateKind, XdgPaths};
use ratatui::backend::CrosstermBackend;
use ratatui::layout::{Constraint, Direction, Layout, Rect};
use ratatui::style::{Color, Modifier, Style};
use ratatui::text::{Line, Span};
use ratatui::widgets::{Block, Borders, List, ListItem, ListState, Paragraph, Wrap};
use ratatui::{Frame, Terminal};
use std::io;
use std::path::PathBuf;
use std::process::Command;
use std::time::Duration;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum View {
    Dashboard,
    NewProject,
    Doctor,
    Settings,
}

struct App {
    paths: XdgPaths,
    settings: UserSettings,
    projects: Vec<ProjectSummary>,
    selected: usize,
    view: View,
    status_line: String,
    new_name: String,
    new_path: String,
    new_template: TemplateKind,
    new_field: usize,
    doctor_report: Option<DoctorReport>,
    should_quit: bool,
}

impl App {
    fn new(paths: &XdgPaths) -> Result<Self> {
        let settings = UserSettings::load(paths)?;
        let projects = project::list_projects(paths)?;
        let default_parent = settings
            .default_projects_dir
            .clone()
            .unwrap_or_else(|| {
                std::env::current_dir()
                    .map(|p| p.display().to_string())
                    .unwrap_or_else(|_| ".".to_string())
            });
        Ok(Self {
            paths: paths.clone(),
            settings,
            projects,
            selected: 0,
            view: View::Dashboard,
            status_line: "Ready. Press N new, O open, E editor, C cook, D doctor, , settings, q quit.".to_string(),
            new_name: String::new(),
            new_path: default_parent,
            new_template: TemplateKind::Empty,
            new_field: 0,
            doctor_report: None,
            should_quit: false,
        })
    }

    fn refresh(&mut self) {
        if let Ok(s) = UserSettings::load(&self.paths) {
            self.settings = s;
        }
        if let Ok(list) = project::list_projects(&self.paths) {
            self.projects = list;
            if self.selected >= self.projects.len() && !self.projects.is_empty() {
                self.selected = self.projects.len() - 1;
            }
        }
    }

    fn selected_project(&self) -> Option<&ProjectSummary> {
        self.projects.get(self.selected)
    }

    fn handle_key(&mut self, key: KeyEvent) {
        if key.kind != KeyEventKind::Press {
            return;
        }
        match self.view {
            View::Dashboard => self.handle_dashboard_key(key),
            View::NewProject => self.handle_new_project_key(key),
            View::Doctor | View::Settings => match key.code {
                KeyCode::Esc | KeyCode::Char('q') | KeyCode::Backspace => {
                    self.view = View::Dashboard;
                }
                KeyCode::Char('f') if self.view == View::Doctor => {
                    let active = self.selected_project().map(|p| PathBuf::from(&p.path));
                    match doctor::run(&self.paths, &self.settings, active.as_deref(), true) {
                        Ok(report) => {
                            self.status_line = format!(
                                "Doctor --fix completed: {} fixed, {} error(s).",
                                report.summary.fixed, report.summary.error
                            );
                            self.doctor_report = Some(report);
                            self.refresh();
                        }
                        Err(e) => self.status_line = format!("Doctor failed: {}", e.message),
                    }
                }
                _ => {}
            },
        }
    }

    fn handle_dashboard_key(&mut self, key: KeyEvent) {
        match key.code {
            KeyCode::Char('q') | KeyCode::Esc => self.should_quit = true,
            KeyCode::Down | KeyCode::Char('j') => {
                if !self.projects.is_empty() {
                    self.selected = (self.selected + 1) % self.projects.len();
                }
            }
            KeyCode::Up | KeyCode::Char('k') => {
                if !self.projects.is_empty() {
                    self.selected = if self.selected == 0 {
                        self.projects.len() - 1
                    } else {
                        self.selected - 1
                    };
                }
            }
            KeyCode::Char('n') | KeyCode::Char('N') => {
                self.new_name.clear();
                self.new_field = 0;
                self.view = View::NewProject;
            }
            KeyCode::Char('o') | KeyCode::Char('O') | KeyCode::Enter => {
                if let Some(proj) = self.selected_project().cloned() {
                    match project::mark_opened(&self.paths, &PathBuf::from(&proj.path)) {
                        Ok(_) => {
                            self.status_line = format!("Active project set to '{}'.", proj.name);
                            self.refresh();
                        }
                        Err(e) => self.status_line = format!("Open failed: {}", e.message),
                    }
                } else {
                    self.status_line = "No project selected. Press N to create one.".to_string();
                }
            }
            KeyCode::Char('e') | KeyCode::Char('E') => {
                if let Some(proj) = self.selected_project().cloned() {
                    let tool = toolchain::find_editor(&self.settings);
                    if let Some(bin) = tool.path {
                        let root = PathBuf::from(&proj.path);
                        let sock = self.paths.daemon_socket(&root);
                        match Command::new(&bin)
                            .current_dir(&root)
                            .env("ONORA_PROJECT", &root)
                            .env("ONORA_DAEMON_SOCKET", &sock)
                            .spawn()
                        {
                            Ok(_) => {
                                self.status_line =
                                    format!("Launched editor for '{}'.", proj.name);
                            }
                            Err(e) => {
                                self.status_line = format!("Failed to launch editor: {e}");
                            }
                        }
                    } else {
                        self.status_line = "onora_editor not found. Build it or configure editor_binary in settings.".to_string();
                    }
                }
            }
            KeyCode::Char('c') | KeyCode::Char('C') => {
                if let Some(proj) = self.selected_project().cloned() {
                    let tool = toolchain::find_cooker(&self.settings);
                    if let Some(bin) = tool.path {
                        let root = PathBuf::from(&proj.path);
                        let cache_dir = project::project_cache_dir(&root).join("textures");
                        let assets_dir = root.join("assets");
                        match Command::new(&bin)
                            .arg(&assets_dir)
                            .arg("--cache-dir")
                            .arg(&cache_dir)
                            .output()
                        {
                            Ok(out) if out.status.success() => {
                                self.status_line = format!("Cooked '{}' cleanly.", proj.name);
                                self.refresh();
                            }
                            Ok(out) => {
                                self.status_line = format!(
                                    "Cook failed (exit {:?}). Run 'onora cook' for details.",
                                    out.status.code()
                                );
                            }
                            Err(e) => self.status_line = format!("Failed to run cooker: {e}"),
                        }
                    } else {
                        self.status_line = "onora_cook not found. Build it or configure cooker_binary in settings.".to_string();
                    }
                }
            }
            KeyCode::Char('d') | KeyCode::Char('D') => {
                let active = self.selected_project().map(|p| PathBuf::from(&p.path));
                match doctor::run(&self.paths, &self.settings, active.as_deref(), false) {
                    Ok(report) => {
                        self.status_line = format!(
                            "Doctor: {} ok, {} warn, {} error (press f to fix).",
                            report.summary.ok, report.summary.warn, report.summary.error
                        );
                        self.doctor_report = Some(report);
                        self.view = View::Doctor;
                    }
                    Err(e) => self.status_line = format!("Doctor failed: {}", e.message),
                }
            }
            KeyCode::Char(',') => {
                self.view = View::Settings;
            }
            KeyCode::Char('r') | KeyCode::Char('R') => {
                self.refresh();
                self.status_line = "Refreshed project list.".to_string();
            }
            _ => {}
        }
    }

    fn handle_new_project_key(&mut self, key: KeyEvent) {
        match key.code {
            KeyCode::Esc => {
                self.view = View::Dashboard;
            }
            KeyCode::Tab | KeyCode::Down => {
                self.new_field = (self.new_field + 1) % 3;
            }
            KeyCode::BackTab | KeyCode::Up => {
                self.new_field = if self.new_field == 0 {
                    2
                } else {
                    self.new_field - 1
                };
            }
            KeyCode::Left | KeyCode::Right | KeyCode::Char(' ') if self.new_field == 2 => {
                self.new_template = match self.new_template {
                    TemplateKind::Empty => TemplateKind::BookOfDead,
                    TemplateKind::BookOfDead => TemplateKind::Empty,
                };
            }
            KeyCode::Backspace => match self.new_field {
                0 => {
                    self.new_name.pop();
                }
                1 => {
                    self.new_path.pop();
                }
                _ => {}
            },
            KeyCode::Char(c) => match self.new_field {
                0 => self.new_name.push(c),
                1 => self.new_path.push(c),
                _ => {}
            },
            KeyCode::Enter => {
                let parent = PathBuf::from(self.new_path.trim());
                let name = self.new_name.trim().to_string();
                match project::create_project(&self.paths, &name, self.new_template, &parent) {
                    Ok(created) => {
                        self.status_line = format!(
                            "Created '{}' at {}",
                            created.manifest.name, created.root
                        );
                        self.refresh();
                        self.view = View::Dashboard;
                    }
                    Err(err) => {
                        self.status_line = format!("Create failed: {}", err.message);
                    }
                }
            }
            _ => {}
        }
    }
}

pub fn run_dashboard(paths: &XdgPaths) -> Result<()> {
    let mut app = App::new(paths)?;
    enable_raw_mode().map_err(|e| OnoraError::new("tui_error", format!("raw mode: {e}")))?;
    let mut stdout = io::stdout();
    execute!(stdout, EnterAlternateScreen)
        .map_err(|e| OnoraError::new("tui_error", format!("enter alt screen: {e}")))?;

    let backend = CrosstermBackend::new(stdout);
    let mut terminal = Terminal::new(backend)
        .map_err(|e| OnoraError::new("tui_error", format!("terminal init: {e}")))?;

    let result = loop_app(&mut terminal, &mut app);

    let _ = disable_raw_mode();
    let _ = execute!(terminal.backend_mut(), LeaveAlternateScreen);
    let _ = terminal.show_cursor();

    result
}

fn loop_app(terminal: &mut Terminal<CrosstermBackend<io::Stdout>>, app: &mut App) -> Result<()> {
    while !app.should_quit {
        terminal
            .draw(|f| render(f, app))
            .map_err(|e| OnoraError::new("tui_error", format!("draw: {e}")))?;
        if event::poll(Duration::from_millis(120))
            .map_err(|e| OnoraError::new("tui_error", format!("event poll: {e}")))?
            && let Event::Key(key) = event::read()
                .map_err(|e| OnoraError::new("tui_error", format!("event read: {e}")))?
        {
            app.handle_key(key);
        }
    }
    Ok(())
}

fn render(frame: &mut Frame<'_>, app: &App) {
    let bg = Color::Rgb(18, 20, 24);
    let panel = Color::Rgb(24, 27, 33);
    let accent = Color::Rgb(92, 174, 255);
    let muted = Color::Rgb(138, 146, 160);

    let area = frame.area();
    let chunks = Layout::default()
        .direction(Direction::Vertical)
        .constraints([
            Constraint::Length(3),
            Constraint::Min(8),
            Constraint::Length(3),
        ])
        .split(area);

    let active_label = app
        .settings
        .active_project
        .as_deref()
        .unwrap_or("(none)");
    let header_text = Line::from(vec![
        Span::styled(
            " ONORA ",
            Style::default()
                .fg(Color::Black)
                .bg(accent)
                .add_modifier(Modifier::BOLD),
        ),
        Span::raw("  "),
        Span::styled("engine ", Style::default().fg(muted)),
        Span::raw(&app.settings.engine_version),
        Span::raw("   "),
        Span::styled("active ", Style::default().fg(muted)),
        Span::raw(active_label),
        Span::raw("   "),
        Span::styled("daemon ", Style::default().fg(muted)),
        Span::styled("offline (M2)", Style::default().fg(Color::Yellow)),
    ]);
    let header = Paragraph::new(header_text).block(
        Block::default()
            .borders(Borders::ALL)
            .style(Style::default().bg(bg))
            .border_style(Style::default().fg(Color::Rgb(54, 60, 72))),
    );
    frame.render_widget(header, chunks[0]);

    match app.view {
        View::Dashboard => render_dashboard(frame, app, chunks[1], panel, accent, muted),
        View::NewProject => render_new_project(frame, app, chunks[1], panel, accent, muted),
        View::Doctor => render_doctor(frame, app, chunks[1], panel, muted),
        View::Settings => render_settings(frame, app, chunks[1], panel, muted),
    }

    let footer = Paragraph::new(Line::from(Span::styled(
        format!(" {} ", app.status_line),
        Style::default().fg(Color::Rgb(210, 216, 226)),
    )))
    .block(
        Block::default()
            .borders(Borders::ALL)
            .title(" Keys: N new | O open | E editor | C cook | D doctor | , settings | q quit ")
            .style(Style::default().bg(bg))
            .border_style(Style::default().fg(Color::Rgb(54, 60, 72))),
    );
    frame.render_widget(footer, chunks[2]);
}

fn render_dashboard(
    frame: &mut Frame<'_>,
    app: &App,
    area: Rect,
    panel: Color,
    accent: Color,
    muted: Color,
) {
    let cols = Layout::default()
        .direction(Direction::Horizontal)
        .constraints([Constraint::Percentage(48), Constraint::Percentage(52)])
        .split(area);

    let items: Vec<ListItem<'_>> = if app.projects.is_empty() {
        vec![ListItem::new(Line::from(Span::styled(
            "No projects yet. Press N to create your first project.",
            Style::default().fg(muted),
        )))]
    } else {
        app.projects
            .iter()
            .map(|p| {
                let health_color = match p.health {
                    "ok" => Color::Green,
                    "warn" => Color::Yellow,
                    _ => Color::Red,
                };
                ListItem::new(vec![
                    Line::from(vec![
                        Span::styled(
                            format!("[{}] ", p.health.to_uppercase()),
                            Style::default().fg(health_color).add_modifier(Modifier::BOLD),
                        ),
                        Span::styled(&p.name, Style::default().add_modifier(Modifier::BOLD)),
                    ]),
                    Line::from(Span::styled(
                        format!(
                            "    scenes={} assets={} source={} cache={}",
                            p.scene_count,
                            p.asset_count,
                            format_bytes(p.source_bytes),
                            format_bytes(p.cache_bytes)
                        ),
                        Style::default().fg(muted),
                    )),
                ])
            })
            .collect()
    };

    let list = List::new(items)
        .block(
            Block::default()
                .borders(Borders::ALL)
                .title(" Projects ")
                .style(Style::default().bg(panel)),
        )
        .highlight_style(
            Style::default()
                .bg(Color::Rgb(38, 48, 64))
                .fg(accent)
                .add_modifier(Modifier::BOLD),
        );
    let mut state = ListState::default();
    if !app.projects.is_empty() {
        state.select(Some(app.selected));
    }
    frame.render_stateful_widget(list, cols[0], &mut state);

    let detail_lines = if let Some(p) = app.selected_project() {
        vec![
            Line::from(vec![
                Span::styled("Name:        ", Style::default().fg(muted)),
                Span::styled(&p.name, Style::default().add_modifier(Modifier::BOLD)),
            ]),
            Line::from(vec![
                Span::styled("ID:          ", Style::default().fg(muted)),
                Span::raw(&p.id),
            ]),
            Line::from(vec![
                Span::styled("Path:        ", Style::default().fg(muted)),
                Span::raw(&p.path),
            ]),
            Line::from(vec![
                Span::styled("Last Opened: ", Style::default().fg(muted)),
                Span::raw(&p.last_opened),
            ]),
            Line::from(vec![
                Span::styled("Scenes:      ", Style::default().fg(muted)),
                Span::raw(p.scene_count.to_string()),
            ]),
            Line::from(vec![
                Span::styled("Assets:      ", Style::default().fg(muted)),
                Span::raw(p.asset_count.to_string()),
            ]),
            Line::from(vec![
                Span::styled("Source Size: ", Style::default().fg(muted)),
                Span::raw(format_bytes(p.source_bytes)),
            ]),
            Line::from(vec![
                Span::styled("Cache Size:  ", Style::default().fg(muted)),
                Span::raw(format_bytes(p.cache_bytes)),
            ]),
            Line::from(vec![
                Span::styled("Health:      ", Style::default().fg(muted)),
                Span::raw(p.health),
            ]),
        ]
    } else {
        vec![
            Line::from("Create your first project"),
            Line::from(""),
            Line::from(Span::styled(
                "Press N to open the inline project wizard.",
                Style::default().fg(muted),
            )),
        ]
    };

    let detail = Paragraph::new(detail_lines)
        .wrap(Wrap { trim: false })
        .block(
            Block::default()
                .borders(Borders::ALL)
                .title(" Project Details ")
                .style(Style::default().bg(panel)),
        );
    frame.render_widget(detail, cols[1]);
}

fn render_new_project(
    frame: &mut Frame<'_>,
    app: &App,
    area: Rect,
    panel: Color,
    accent: Color,
    muted: Color,
) {
    let field_style = |idx: usize| {
        if app.new_field == idx {
            Style::default().fg(accent).add_modifier(Modifier::BOLD)
        } else {
            Style::default()
        }
    };
    let lines = vec![
        Line::from(Span::styled(
            "Use Tab/Up/Down to switch fields, Left/Right/Space to toggle template, Enter to create, Esc to cancel.",
            Style::default().fg(muted),
        )),
        Line::from(""),
        Line::from(vec![
            Span::styled("Name:     ", field_style(0)),
            Span::raw(&app.new_name),
        ]),
        Line::from(vec![
            Span::styled("Location: ", field_style(1)),
            Span::raw(&app.new_path),
        ]),
        Line::from(vec![
            Span::styled("Template: ", field_style(2)),
            Span::raw(format!(
                "{} ({})",
                app.new_template.as_str(),
                app.new_template.description()
            )),
        ]),
    ];
    let form = Paragraph::new(lines).wrap(Wrap { trim: false }).block(
        Block::default()
            .borders(Borders::ALL)
            .title(" New Project ")
            .style(Style::default().bg(panel)),
    );
    frame.render_widget(form, area);
}

fn render_doctor(frame: &mut Frame<'_>, app: &App, area: Rect, panel: Color, muted: Color) {
    let mut lines = Vec::new();
    if let Some(report) = &app.doctor_report {
        for check in &report.checks {
            let (tag, color) = match check.status {
                CheckStatus::Ok => ("OK  ", Color::Green),
                CheckStatus::Warn => ("WARN", Color::Yellow),
                CheckStatus::Error => ("ERR ", Color::Red),
            };
            lines.push(Line::from(vec![
                Span::styled(format!("[{tag}] "), Style::default().fg(color)),
                Span::styled(&check.id, Style::default().add_modifier(Modifier::BOLD)),
                Span::raw(": "),
                Span::raw(&check.message),
            ]));
            if let Some(hint) = &check.hint {
                lines.push(Line::from(Span::styled(
                    format!("       hint: {hint}"),
                    Style::default().fg(muted),
                )));
            }
        }
    } else {
        lines.push(Line::from("No doctor report available."));
    }
    let widget = Paragraph::new(lines).wrap(Wrap { trim: false }).block(
        Block::default()
            .borders(Borders::ALL)
            .title(" Doctor (f to fix, Esc to return) ")
            .style(Style::default().bg(panel)),
    );
    frame.render_widget(widget, area);
}

fn render_settings(frame: &mut Frame<'_>, app: &App, area: Rect, panel: Color, muted: Color) {
    let pretty = serde_json::to_string_pretty(&app.settings).unwrap_or_default();
    let mut lines: Vec<Line<'_>> = vec![
        Line::from(Span::styled(
            format!("File: {}", app.paths.settings_file().display()),
            Style::default().fg(muted),
        )),
        Line::from(""),
    ];
    for l in pretty.lines() {
        lines.push(Line::from(l.to_string()));
    }
    let widget = Paragraph::new(lines).wrap(Wrap { trim: false }).block(
        Block::default()
            .borders(Borders::ALL)
            .title(" Settings (Esc to return) ")
            .style(Style::default().bg(panel)),
    );
    frame.render_widget(widget, area);
}
