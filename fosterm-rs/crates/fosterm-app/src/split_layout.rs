//! Multi-pane outer split layout tree per tab (Task 3.1).
//!
//! Each `TabWorkspace` owns a binary `SplitNode` tree referencing panes by `PaneId`
//! and tracks `focused_pane` + `has_unread` background activity badge.
//! Moving, merging, or detaching a pane between workspaces never touches or interrupts
//! its underlying SSH / ConPTY / Serial transport.

use crate::pane::PaneId;
use windows_sys::Win32::Foundation::RECT;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum SplitOrientation {
    /// Side-by-side (left | right).
    Vertical,
    /// Stacked (top / bottom).
    Horizontal,
}

#[derive(Debug, Clone)]
pub enum SplitNode {
    Leaf(PaneId),
    Split {
        orientation: SplitOrientation,
        ratio: f32,
        first: Box<SplitNode>,
        second: Box<SplitNode>,
    },
}

impl SplitNode {
    pub fn pane_ids(&self, out: &mut Vec<PaneId>) {
        match self {
            SplitNode::Leaf(id) => out.push(*id),
            SplitNode::Split { first, second, .. } => {
                first.pane_ids(out);
                second.pane_ids(out);
            }
        }
    }

    pub fn contains(&self, target: PaneId) -> bool {
        match self {
            SplitNode::Leaf(id) => *id == target,
            SplitNode::Split { first, second, .. } => {
                first.contains(target) || second.contains(target)
            }
        }
    }

    pub fn first_pane(&self) -> PaneId {
        match self {
            SplitNode::Leaf(id) => *id,
            SplitNode::Split { first, .. } => first.first_pane(),
        }
    }

    /// Replace `target` leaf with a 50/50 split containing `(target, new_pane)`.
    pub fn split_leaf(
        &mut self,
        target: PaneId,
        new_pane: PaneId,
        orientation: SplitOrientation,
    ) -> bool {
        match self {
            SplitNode::Leaf(id) if *id == target => {
                let old = *id;
                *self = SplitNode::Split {
                    orientation,
                    ratio: 0.5,
                    first: Box::new(SplitNode::Leaf(old)),
                    second: Box::new(SplitNode::Leaf(new_pane)),
                };
                true
            }
            SplitNode::Leaf(_) => false,
            SplitNode::Split { first, second, .. } => {
                first.split_leaf(target, new_pane, orientation)
                    || second.split_leaf(target, new_pane, orientation)
            }
        }
    }

    /// Remove `target` from the tree, promoting its sibling node upward.
    /// Returns `None` if the tree itself was just `Leaf(target)`.
    pub fn remove_leaf(self, target: PaneId) -> (Option<SplitNode>, bool) {
        match self {
            SplitNode::Leaf(id) => {
                if id == target {
                    (None, true)
                } else {
                    (Some(SplitNode::Leaf(id)), false)
                }
            }
            SplitNode::Split {
                orientation,
                ratio,
                first,
                second,
            } => {
                let (new_first, removed_l) = first.remove_leaf(target);
                if removed_l {
                    return match new_first {
                        Some(f) => (
                            Some(SplitNode::Split {
                                orientation,
                                ratio,
                                first: Box::new(f),
                                second,
                            }),
                            true,
                        ),
                        None => (Some(*second), true),
                    };
                }
                let (new_second, removed_r) = second.remove_leaf(target);
                if removed_r {
                    return match new_second {
                        Some(s) => (
                            Some(SplitNode::Split {
                                orientation,
                                ratio,
                                first: Box::new(new_first.unwrap()),
                                second: Box::new(s),
                            }),
                            true,
                        ),
                        None => (new_first, true),
                    };
                }
                (
                    Some(SplitNode::Split {
                        orientation,
                        ratio,
                        first: Box::new(new_first.unwrap()),
                        second: Box::new(new_second.unwrap()),
                    }),
                    false,
                )
            }
        }
    }

    /// Compute pixel rectangles for every leaf pane inside `area`, leaving `gap` px divider space.
    pub fn compute_layout(&self, area: RECT, gap: i32, out: &mut Vec<(PaneId, RECT)>) {
        match self {
            SplitNode::Leaf(id) => out.push((*id, area)),
            SplitNode::Split {
                orientation,
                ratio,
                first,
                second,
            } => {
                let r = ratio.clamp(0.15, 0.85);
                match orientation {
                    SplitOrientation::Vertical => {
                        let total_w = (area.right - area.left).max(gap + 2);
                        let w1 = (((total_w - gap) as f32) * r).round() as i32;
                        let r1 = RECT {
                            left: area.left,
                            top: area.top,
                            right: area.left + w1.max(1),
                            bottom: area.bottom,
                        };
                        let r2 = RECT {
                            left: (r1.right + gap).min(area.right - 1),
                            top: area.top,
                            right: area.right,
                            bottom: area.bottom,
                        };
                        first.compute_layout(r1, gap, out);
                        second.compute_layout(r2, gap, out);
                    }
                    SplitOrientation::Horizontal => {
                        let total_h = (area.bottom - area.top).max(gap + 2);
                        let h1 = (((total_h - gap) as f32) * r).round() as i32;
                        let r1 = RECT {
                            left: area.left,
                            top: area.top,
                            right: area.right,
                            bottom: area.top + h1.max(1),
                        };
                        let r2 = RECT {
                            left: area.left,
                            top: (r1.bottom + gap).min(area.bottom - 1),
                            right: area.right,
                            bottom: area.bottom,
                        };
                        first.compute_layout(r1, gap, out);
                        second.compute_layout(r2, gap, out);
                    }
                }
            }
        }
    }
}

/// Top-level tab entry owning one or more split panes.
#[derive(Debug, Clone)]
pub struct TabWorkspace {
    pub root: SplitNode,
    pub focused_pane: PaneId,
    /// Set when a non-active tab receives background terminal output (Task 3.2).
    pub has_unread: bool,
}

impl TabWorkspace {
    pub fn new(pane_id: PaneId) -> Self {
        Self {
            root: SplitNode::Leaf(pane_id),
            focused_pane: pane_id,
            has_unread: false,
        }
    }

    pub fn pane_ids(&self) -> Vec<PaneId> {
        let mut out = Vec::new();
        self.root.pane_ids(&mut out);
        out
    }

    pub fn is_split(&self) -> bool {
        matches!(self.root, SplitNode::Split { .. })
    }

    pub fn contains(&self, pane_id: PaneId) -> bool {
        self.root.contains(pane_id)
    }

    pub fn split_focused(&mut self, new_pane: PaneId, orientation: SplitOrientation) {
        if self.root.split_leaf(self.focused_pane, new_pane, orientation) {
            self.focused_pane = new_pane;
        }
    }

    pub fn merge_right(&mut self, other_root: SplitNode, other_focus: PaneId) {
        let old = std::mem::replace(&mut self.root, SplitNode::Leaf(self.focused_pane));
        self.root = SplitNode::Split {
            orientation: SplitOrientation::Vertical,
            ratio: 0.5,
            first: Box::new(old),
            second: Box::new(other_root),
        };
        self.focused_pane = other_focus;
    }

    /// Remove `pane_id` from this tab workspace.
    /// Returns `true` if the workspace still has remaining panes (updating `focused_pane`),
    /// or `false` if this was the last pane and the tab itself should be removed.
    pub fn remove_pane(&mut self, pane_id: PaneId) -> bool {
        let old = std::mem::replace(&mut self.root, SplitNode::Leaf(pane_id));
        let (remaining, _removed) = old.remove_leaf(pane_id);
        match remaining {
            Some(new_root) => {
                if self.focused_pane == pane_id || !new_root.contains(self.focused_pane) {
                    self.focused_pane = new_root.first_pane();
                }
                self.root = new_root;
                true
            }
            None => false,
        }
    }

    pub fn compute_layout(&self, area: RECT, gap: i32) -> Vec<(PaneId, RECT)> {
        let mut out = Vec::new();
        self.root.compute_layout(area, gap, &mut out);
        out
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn split_merge_detach_and_sibling_promotion_preserve_all_panes() {
        let mut ws = TabWorkspace::new(PaneId(1));
        ws.split_focused(PaneId(2), SplitOrientation::Vertical);
        ws.split_focused(PaneId(3), SplitOrientation::Horizontal);
        assert_eq!(ws.pane_ids(), vec![PaneId(1), PaneId(2), PaneId(3)]);
        assert_eq!(ws.focused_pane, PaneId(3));

        let area = RECT { left: 0, top: 0, right: 1004, bottom: 604 };
        let rects = ws.compute_layout(area, 4);
        assert_eq!(rects.len(), 3);
        assert_eq!(rects[0].0, PaneId(1));
        assert_eq!(rects[0].1.right - rects[0].1.left, 500);
        assert_eq!(rects[1].0, PaneId(2));
        assert_eq!(rects[2].0, PaneId(3));
        assert_eq!(rects[1].1.left, 504);
        assert!(rects[2].1.top > rects[1].1.bottom);

        // Removing focused pane 3 promotes sibling pane 2 cleanly without affecting pane 1.
        assert!(ws.remove_pane(PaneId(3)));
        assert_eq!(ws.pane_ids(), vec![PaneId(1), PaneId(2)]);
        assert_eq!(ws.focused_pane, PaneId(1));

        // Merge another tab workspace cleanly.
        let other = TabWorkspace::new(PaneId(4));
        ws.merge_right(other.root, other.focused_pane);
        assert_eq!(ws.pane_ids(), vec![PaneId(1), PaneId(2), PaneId(4)]);
        assert_eq!(ws.focused_pane, PaneId(4));
    }
}
