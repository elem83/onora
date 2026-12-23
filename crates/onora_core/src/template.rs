use crate::errors::{OnoraError, Result};
use serde::{Deserialize, Serialize};
use std::fs;
use std::path::Path;
use std::str::FromStr;

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "kebab-case")]
pub enum TemplateKind {
    Empty,
    BookOfDead,
}

impl TemplateKind {
    pub fn as_str(self) -> &'static str {
        match self {
            Self::Empty => "empty",
            Self::BookOfDead => "book-of-dead",
        }
    }

    pub fn description(self) -> &'static str {
        match self {
            Self::Empty => "Minimal project with 1 scene, 1 material, README, and .onora/",
            Self::BookOfDead => "Environment starter with room blockout scene, material, README, and .onora/",
        }
    }
}

impl FromStr for TemplateKind {
    type Err = OnoraError;

    fn from_str(s: &str) -> Result<Self> {
        match s {
            "empty" => Ok(Self::Empty),
            "book-of-dead" => Ok(Self::BookOfDead),
            other => Err(OnoraError::invalid_argument(
                "template",
                format!("Unknown template '{other}'"),
            )
            .with_hint("Use 'empty' or 'book-of-dead'.")),
        }
    }
}

pub struct TemplateVars<'a> {
    pub name: &'a str,
    pub id: &'a str,
    pub created_at: &'a str,
    pub engine_version: &'a str,
}

pub struct TemplateSummary {
    pub created_files: Vec<String>,
}

pub fn instantiate(root: &Path, kind: TemplateKind, vars: &TemplateVars<'_>) -> Result<TemplateSummary> {
    let mut created_files = Vec::new();

    let dirs = [
        ".onora/cache",
        ".onora/recipes",
        ".onora/thumbnails",
        ".onora/local",
        "assets/models",
        "assets/textures",
        "assets/materials",
        "assets/scenes",
        "assets/prefabs",
        "assets/packs",
    ];
    for rel in dirs {
        let dir = root.join(rel);
        fs::create_dir_all(&dir).map_err(|e| OnoraError::io(&dir, e))?;
    }

    let scene_json = match kind {
        TemplateKind::Empty => render(EMPTY_SCENE, vars),
        TemplateKind::BookOfDead => render(BOOK_OF_DEAD_SCENE, vars),
    };
    write_file(root, "assets/scenes/main.scene.json", &scene_json, &mut created_files)?;

    let material_json = render(DEFAULT_MATERIAL, vars);
    write_file(
        root,
        "assets/materials/default.material.json",
        &material_json,
        &mut created_files,
    )?;

    let collections_json = render(DEFAULT_COLLECTIONS, vars);
    write_file(
        root,
        ".onora/collections.json",
        &collections_json,
        &mut created_files,
    )?;

    let readme = render(README_TEMPLATE, vars);
    write_file(root, "README.md", &readme, &mut created_files)?;

    let gitignore = ".onora/cache/\n.onora/thumbnails/\n.onora/local/\n.onora/registry.db*\n";
    write_file(root, ".gitignore", gitignore, &mut created_files)?;

    Ok(TemplateSummary { created_files })
}

fn render(template: &str, vars: &TemplateVars<'_>) -> String {
    template
        .replace("{{name}}", vars.name)
        .replace("{{id}}", vars.id)
        .replace("{{created_at}}", vars.created_at)
        .replace("{{engine_version}}", vars.engine_version)
}

fn write_file(
    root: &Path,
    rel: &str,
    contents: &str,
    created_files: &mut Vec<String>,
) -> Result<()> {
    let path = root.join(rel);
    if let Some(parent) = path.parent() {
        fs::create_dir_all(parent).map_err(|e| OnoraError::io(parent, e))?;
    }
    fs::write(&path, contents).map_err(|e| OnoraError::io(&path, e))?;
    created_files.push(rel.to_string());
    Ok(())
}

const EMPTY_SCENE: &str = r#"{
  "version": 1,
  "name": "{{name}} - Main",
  "camera": { "position": [0.0, 1.5, 4.0], "yawDeg": -90.0, "pitchDeg": -10.0, "fovDeg": 50.0, "scripts": [] },
  "environment": { "sunElevationDeg": 35.0, "sunAzimuthDeg": 135.0, "sunIntensity": 3.0, "ambient": 0.25, "exposureEv": 0.0, "bloomStrength": 0.02 },
  "shaders": { "materialBindings": [] },
  "entities": [],
  "lights": []
}
"#;

const BOOK_OF_DEAD_SCENE: &str = r#"{
  "version": 1,
  "name": "{{name}} - Room Blockout",
  "camera": { "position": [0.0, 1.7, 5.5], "yawDeg": -90.0, "pitchDeg": -8.0, "fovDeg": 55.0, "scripts": [] },
  "environment": { "sunElevationDeg": 22.0, "sunAzimuthDeg": 115.0, "sunIntensity": 3.2, "ambient": 0.2, "exposureEv": 0.0, "bloomStrength": 0.03 },
  "shaders": { "materialBindings": [] },
  "entities": [],
  "lights": [
    {
      "name": "Key Light",
      "type": "point",
      "position": [0.0, 3.0, 0.0],
      "color": [1.0, 0.92, 0.8],
      "intensity": 25.0,
      "radius": 12.0
    }
  ]
}
"#;

const DEFAULT_MATERIAL: &str = r#"{
  "name": "default",
  "graph": {
    "version": 2,
    "props": {
      "blendMode": "opaque",
      "shadingModel": "default_lit",
      "twoSided": false
    },
    "nodes": [
      { "guid": 1, "type": "VectorParameter", "name": "Base Color", "parameter": "base_color", "group": "Surface", "x": 40, "y": 60, "values": [0.55, 0.55, 0.55, 1.0] },
      { "guid": 2, "type": "ScalarParameter", "name": "Roughness", "parameter": "roughness", "group": "Surface", "hasRange": true, "minValue": 0.05, "maxValue": 1.0, "x": 40, "y": 220, "values": [0.65] },
      { "guid": 3, "type": "ScalarParameter", "name": "Metallic", "parameter": "metallic", "group": "Surface", "hasRange": true, "minValue": 0.0, "maxValue": 1.0, "x": 40, "y": 340, "values": [0.0] }
    ],
    "edges": [
      { "fromGuid": 1, "fromPin": "RGB", "toGuid": 0, "toPin": "BaseColor" },
      { "fromGuid": 2, "fromPin": "Value", "toGuid": 0, "toPin": "Roughness" },
      { "fromGuid": 3, "fromPin": "Value", "toGuid": 0, "toPin": "Metallic" }
    ]
  }
}
"#;

const DEFAULT_COLLECTIONS: &str = r#"{
  "version": 1,
  "collections": [
    { "id": "all", "name": "All Assets", "query": "" },
    { "id": "scenes", "name": "Scenes", "query": "type:scene" },
    { "id": "materials", "name": "Materials", "query": "type:material" },
    { "id": "meshes", "name": "Meshes", "query": "type:mesh" },
    { "id": "textures", "name": "Textures", "query": "type:texture" }
  ]
}
"#;

const README_TEMPLATE: &str = r#"# {{name}}

Onora project created at `{{created_at}}` (project id `{{id}}`, engine `{{engine_version}}`).

## Commands

```bash
onora open . --editor
onora cook --all
onora doctor
```
"#;
