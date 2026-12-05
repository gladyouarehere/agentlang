patch work_queue base #3631565658177f712806141e3d800dbf3d291813d59c2e685a0b8bde027aee3a {
    /// Wrong on purpose: reads the old slots from `head` without wrapping around the old
    /// capacity. It type-checks, but on a queue that has wrapped around it indexes past the end
    /// of `old.items` and traps.
    migrate QueueState#8fe9800643624f547980835c1bc6a046a9e2a55a01c1f6da350c6e001cc4c6db -> QueueState (old) {
        let mut next: QueueState = QueueState { items: [0; _], head: 0usize, ..old };
        for i in 0usize..old.len {
            next.items[i] = old.items[old.head + i];
        }
        return next;
    }
}
