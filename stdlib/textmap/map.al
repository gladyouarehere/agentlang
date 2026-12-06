pub struct Entry {
    key: String,
    value: Element,
}

pub struct Map {
    entries: Seq<Entry>,
    buckets: Seq<usize>,
}

pub fn new() -> Map {
    return Map { entries: seq_new(), buckets: seq_new() };
}

pub fn len(in map: Map) -> usize {
    return seq_len(in map.entries);
}

fn hash(in key: String) -> u64 {
    let mut result = 14695981039346656037u64;
    for i in 0..string_len(in key) {
        result = wrapping_mul(result ^ cast<u64>(string_byte(in key, i)), 1099511628211u64);
    }
    return result;
}

fn empty_slot(in buckets: Seq<usize>, in key: String) -> usize {
    let count = seq_len(in buckets);
    let mut slot = cast<usize>(hash(in key) % cast<u64>(count));
    while buckets[slot] != 0 {
        slot = (slot + 1) % count;
    }
    return slot;
}

fn find_slot(in map: Map, in key: String) -> usize {
    let count = seq_len(in map.buckets);
    let mut slot = cast<usize>(hash(in key) % cast<u64>(count));
    while map.buckets[slot] != 0 {
        let entry = map.buckets[slot] - 1;
        if string_eq(in map.entries[entry].key, in key) {
            return slot;
        }
        slot = (slot + 1) % count;
    }
    return slot;
}

pub fn index(in map: Map, in key: String) -> Option<usize> {
    if seq_len(in map.buckets) == 0 {
        return None;
    }
    let slot = find_slot(in map, in key);
    if map.buckets[slot] == 0 {
        return None;
    }
    return Some(map.buckets[slot] - 1);
}

pub fn same_keys(in a: Map, in b: Map) -> bool {
    if len(in a) != len(in b) {
        return false;
    }
    for i in 0..len(in a) {
        if is_none(index(in b, in a.entries[i].key)) {
            return false;
        }
    }
    return true;
}

pub fn insert(inout map: Map, move entry: Entry) -> bool {
    let count = seq_len(in map.buckets);
    if count != 0 {
        let slot = find_slot(in map, in entry.key);
        if map.buckets[slot] != 0 {
            let i = map.buckets[slot] - 1;
            swap(inout map.entries[i], inout entry);
            return false;
        }
        if len(in map) + 1 <= count / 2 {
            let i = len(in map) + 1;
            seq_push(inout map.entries, move entry);
            map.buckets[slot] = i;
            return true;
        }
    }

    let mut capacity = 16usize;
    if count != 0 {
        capacity = count * 2;
    }
    let mut next: Seq<usize> = seq_new();
    for i in 0..capacity {
        seq_push(inout next, 0);
    }
    for i in 0..len(in map) {
        let slot = empty_slot(in next, in map.entries[i].key);
        next[slot] = i + 1;
    }
    let slot = empty_slot(in next, in entry.key);
    next[slot] = len(in map) + 1;
    seq_push(inout map.entries, move entry);
    map.buckets = move next;
    return true;
}

pub fn remove(inout map: Map, in key: String) -> bool {
    if seq_len(in map.buckets) == 0 {
        return false;
    }
    let slot = find_slot(in map, in key);
    if map.buckets[slot] == 0 {
        return false;
    }
    let removed_index = map.buckets[slot] - 1;
    if len(in map) == 1 {
        let removed = seq_remove(inout map.entries, removed_index);
        map.buckets = seq_new();
        return true;
    }

    let mut next: Seq<usize> = seq_new();
    for i in 0..seq_len(in map.buckets) {
        seq_push(inout next, 0);
    }
    for i in 0..len(in map) {
        if i != removed_index {
            let dest = empty_slot(in next, in map.entries[i].key);
            let mut index = i + 1;
            if i > removed_index {
                index = i;
            }
            next[dest] = index;
        }
    }
    let removed = seq_remove(inout map.entries, removed_index);
    map.buckets = move next;
    return true;
}
