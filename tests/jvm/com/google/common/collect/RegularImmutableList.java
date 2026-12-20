package com.google.common.collect;

import java.util.AbstractList;

public final class RegularImmutableList extends AbstractList<Object> {
    private final Object[] array;

    public RegularImmutableList(Object... entries) {
        array = entries.clone();
    }

    @Override public Object get(int index) { return array[index]; }
    @Override public int size() { return array.length; }
}
