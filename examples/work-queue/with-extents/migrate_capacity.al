patch work_queue base #3631565658177f712806141e3d800dbf3d291813d59c2e685a0b8bde027aee3a {
    /// Changes the capacity: copies the queued jobs oldest first to slots 0.., so a ring that had
    /// wrapped around stays in FIFO order. `old.items.len` is the old capacity, `[0; _]` takes
    /// the new one; the free slots hold 0 and `head` restarts at 0.
    migrate QueueState#8fe9800643624f547980835c1bc6a046a9e2a55a01c1f6da350c6e001cc4c6db -> QueueState (old) {
        let mut next: QueueState = QueueState { items: [0; _], head: 0usize, ..old };
        for i in 0usize..old.len {
            next.items[i] = old.items[(old.head + i) % old.items.len];
        }
        return next;
    }
}
