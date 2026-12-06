let counter = al_event_open();
let alias = counter;
assert al_event_add(alias, 2) == 0;
assert al_event_add(counter, 3) == 0;
assert al_event_take(alias) == 5;
assert al_event_close(counter);
assert !al_event_close(alias);
assert al_event_take(alias) == -9;
println("closed aliases rejected");
