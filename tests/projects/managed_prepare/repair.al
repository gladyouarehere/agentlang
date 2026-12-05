patch work_queue base #bfc6b79cbaa5002c8b8fc14c992e168c9faa31851dc46da6e0e22c4f490b82ef {
    /// Same-schema repair of the live program: clears the refusal counter, keeps every queued job.
    migrate QueueState#8fe9800643624f547980835c1bc6a046a9e2a55a01c1f6da350c6e001cc4c6db -> QueueState (old) {
        return QueueState { rejected: 0u64, ..old };
    }
}
