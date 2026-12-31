pub trait UndoCommand: Send {
    fn label(&self) -> &str;
    fn undo(&mut self);
    fn redo(&mut self);
}

pub struct UndoStack {
    undo: Vec<Box<dyn UndoCommand>>,
    redo: Vec<Box<dyn UndoCommand>>,
    limit: usize,
}

impl UndoStack {
    pub fn new(limit: usize) -> Self {
        Self {
            undo: Vec::new(),
            redo: Vec::new(),
            limit,
        }
    }

    pub fn push(&mut self, command: Box<dyn UndoCommand>) {
        self.redo.clear();
        if self.undo.len() >= self.limit && self.limit > 0 {
            self.undo.remove(0);
        }
        self.undo.push(command);
    }

    pub fn undo(&mut self) -> Option<&str> {
        let mut cmd = self.undo.pop()?;
        cmd.undo();
        self.redo.push(cmd);
        self.redo.last().map(|c| c.label())
    }

    pub fn redo(&mut self) -> Option<&str> {
        let mut cmd = self.redo.pop()?;
        cmd.redo();
        self.undo.push(cmd);
        self.undo.last().map(|c| c.label())
    }

    pub fn can_undo(&self) -> bool {
        !self.undo.is_empty()
    }

    pub fn can_redo(&self) -> bool {
        !self.redo.is_empty()
    }

    pub fn clear(&mut self) {
        self.undo.clear();
        self.redo.clear();
    }
}

impl Default for UndoStack {
    fn default() -> Self {
        Self::new(256)
    }
}
