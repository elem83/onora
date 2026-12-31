#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
pub enum DockZone {
    Left,
    Center,
    Right,
    Bottom,
}

#[derive(Clone, Debug)]
pub struct PanelDescriptor {
    pub id: &'static str,
    pub title: &'static str,
    pub dock: DockZone,
    pub status: PanelStatus,
    pub summary: &'static str,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum PanelStatus {
    Ready,
    TodoUi,
}

#[derive(Clone, Debug)]
pub struct CommandDescriptor {
    pub id: &'static str,
    pub title: &'static str,
    pub category: &'static str,
    pub keybind: Option<&'static str>,
}

pub trait EditorTool: Send + Sync {
    fn id(&self) -> &'static str;
    fn name(&self) -> &'static str;
    fn panels(&self) -> Vec<PanelDescriptor>;
    fn commands(&self) -> Vec<CommandDescriptor>;
}

#[derive(Default)]
pub struct ToolRegistry {
    tools: Vec<Box<dyn EditorTool>>,
    panels: Vec<PanelDescriptor>,
    commands: Vec<CommandDescriptor>,
}

impl ToolRegistry {
    pub fn new() -> Self {
        Self::default()
    }

    pub fn register<T: EditorTool + 'static>(&mut self, tool: T) {
        self.panels.extend(tool.panels());
        self.commands.extend(tool.commands());
        self.tools.push(Box::new(tool));
    }

    pub fn tools(&self) -> &[Box<dyn EditorTool>] {
        &self.tools
    }

    pub fn panels(&self) -> &[PanelDescriptor] {
        &self.panels
    }

    pub fn commands(&self) -> &[CommandDescriptor] {
        &self.commands
    }

    pub fn panels_in_zone(&self, zone: DockZone) -> impl Iterator<Item = &PanelDescriptor> {
        self.panels.iter().filter(move |p| p.dock == zone)
    }
}
