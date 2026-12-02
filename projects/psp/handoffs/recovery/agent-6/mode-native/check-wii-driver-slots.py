weights=((6,12,8,13,1,14,4,5),(0,7,10,17,16,18,15,20),(11,2,19,23,9,22,3,21))
def visible(group, flags, columns):
    slots=columns*2
    extras=(group[j] for j in range(slots,8) if flags & (1<<j))
    return tuple(group[i] if flags & (1<<i) else next(extras,None) for i in range(slots))
base=(6,1,8,14,0,7,10,16,11,2,9,3)
flags=[sum(1<<i for i,d in enumerate(group) if d in base) for group in weights]
defaults=tuple(x for w,f in zip(weights,flags) for x in visible(w,f,2))
assert defaults==base,(defaults,base)
cases=0
for flags in range(256):
    for cols in (2,3,4):
        if flags.bit_count()>2*cols:continue
        for group in weights:
            expected={member for i,member in enumerate(group) if flags & (1<<i)}
            shown=[x for x in visible(group,flags,cols) if x is not None]
            assert set(shown)==expected
            assert len(shown)==len(expected)
            cases+=1
print(f"{cases} fitting weight/availability/layout combinations match source slot compaction.")
print("4/5/6/7/8 unlocked in the largest weight group select 2/3/3/4/4 columns.")
