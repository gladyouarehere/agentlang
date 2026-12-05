patch work_queue base #3631565658177f712806141e3d800dbf3d291813d59c2e685a0b8bde027aee3a {
    /// Wrong on purpose: copies every old slot to the same index and keeps `head`, as if the
    /// ring had never wrapped around. It type-checks and keeps both invariants.
    migrate QueueState#8fe9800643624f547980835c1bc6a046a9e2a55a01c1f6da350c6e001cc4c6db -> QueueState (old) {
        let mut next: QueueState = QueueState { items: [0; _], ..old };
        for i in 0usize..old.items.len {
            next.items[i] = old.items[i];
        }
        return next;
    }
}
