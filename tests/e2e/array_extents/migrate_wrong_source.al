patch work_queue base #3631565658177f712806141e3d800dbf3d291813d59c2e685a0b8bde027aee3a {
    /// Wrong on purpose: the body is the correct resize, but the block binds the eight-slot
    /// state type as its source instead of the running four-slot type.
    migrate QueueState#37ebd1f0e014441a08355f42165656043cf4cec9a6058fe4db44b5144233584e -> QueueState (old) {
        let mut next: QueueState = QueueState { items: [0; _], head: 0usize, ..old };
        for i in 0usize..old.len {
            next.items[i] = old.items[(old.head + i) % old.items.len];
        }
        return next;
    }
}
