use std::time::{Duration, Instant};

#[derive(Clone, Debug)]
pub struct StateClock {
    observed_generation: u64,
    last_change: Instant,
    idle_threshold: Duration,
    active_interval: Duration,
    idle_interval: Duration,
}

impl StateClock {
    pub fn new(idle_threshold: Duration, active_interval: Duration, idle_interval: Duration) -> Self {
        Self {
            observed_generation: 0,
            last_change: Instant::now(),
            idle_threshold,
            active_interval,
            idle_interval,
        }
    }

    pub fn observe(&mut self, current_generation: u64) -> bool {
        if current_generation != self.observed_generation {
            self.observed_generation = current_generation;
            self.last_change = Instant::now();
            return true;
        }
        false
    }

    pub fn observed_generation(&self) -> u64 {
        self.observed_generation
    }

    pub fn is_idle(&self) -> bool {
        self.last_change.elapsed() >= self.idle_threshold
    }

    pub fn poll_interval(&self) -> Duration {
        if self.is_idle() {
            self.idle_interval
        } else {
            self.active_interval
        }
    }
}

impl Default for StateClock {
    fn default() -> Self {
        Self::new(
            Duration::from_millis(500),
            Duration::from_millis(16),
            Duration::from_millis(100),
        )
    }
}
