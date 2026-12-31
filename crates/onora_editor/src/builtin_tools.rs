use onora_editor_core::{
    CommandDescriptor, DockZone, EditorTool, PanelDescriptor, PanelStatus, ToolRegistry,
};

struct CoreSceneTool;

impl EditorTool for CoreSceneTool {
    fn id(&self) -> &'static str {
        "core.scene"
    }

    fn name(&self) -> &'static str {
        "Scene"
    }

    fn panels(&self) -> Vec<PanelDescriptor> {
        vec![
            PanelDescriptor {
                id: "core.hierarchy",
                title: "Hierarchy",
                dock: DockZone::Left,
                status: PanelStatus::Ready,
                summary: "Scene entity list",
            },
            PanelDescriptor {
                id: "core.viewport",
                title: "Viewport",
                dock: DockZone::Center,
                status: PanelStatus::Ready,
                summary: "Zero-copy Vulkan DMA-BUF viewport",
            },
            PanelDescriptor {
                id: "core.inspector",
                title: "Inspector",
                dock: DockZone::Right,
                status: PanelStatus::Ready,
                summary: "Selected entity transform and components",
            },
            PanelDescriptor {
                id: "core.assets",
                title: "Assets",
                dock: DockZone::Bottom,
                status: PanelStatus::Ready,
                summary: "Project assets directory",
            },
            PanelDescriptor {
                id: "core.profiler",
                title: "Profiler",
                dock: DockZone::Bottom,
                status: PanelStatus::Ready,
                summary: "Frame timing and scene statistics",
            },
        ]
    }

    fn commands(&self) -> Vec<CommandDescriptor> {
        vec![
            CommandDescriptor {
                id: "scene.save",
                title: "Save Scene",
                category: "File",
                keybind: Some("Ctrl+S"),
            },
            CommandDescriptor {
                id: "scene.reload",
                title: "Reload Scene",
                category: "File",
                keybind: Some("Ctrl+R"),
            },
            CommandDescriptor {
                id: "scene.focus",
                title: "Focus Scene",
                category: "View",
                keybind: Some("F"),
            },
            CommandDescriptor {
                id: "edit.undo",
                title: "Undo",
                category: "Edit",
                keybind: Some("Ctrl+Z"),
            },
            CommandDescriptor {
                id: "edit.redo",
                title: "Redo",
                category: "Edit",
                keybind: Some("Ctrl+Y"),
            },
            CommandDescriptor {
                id: "edit.delete",
                title: "Delete Selected",
                category: "Edit",
                keybind: Some("Del"),
            },
        ]
    }
}

pub fn build_default_registry() -> ToolRegistry {
    let mut registry = ToolRegistry::new();
    registry.register(CoreSceneTool);
    registry
}
