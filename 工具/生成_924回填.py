M = (1<<64)-1
def s64(u):
    u &= M
    return u - (1<<64) if u >= (1<<63) else u
def mask(w): return M if w==64 else ((1<<w)-1)
def op(a,b,sa,sb,w,back):
    A=a&M; B=b&M; m=mask(w)
    segA=(A>>sa)&m; segB=(B>>sb)&m
    B2=(B & ~(m<<sb) & M) | ((segA<<sb)&M)
    A2=(A & ~(m<<back) & M) | ((segB<<back)&M)
    return [s64(A2), s64(B2)]
cases=[(18,13312,0,8,8,0),(18,13312,0,8,8,8),(43981,4660,4,4,8,12),
       (61680,3855,4,12,8,0),(255,65280,0,8,8,8),(1,2,0,0,1,1),
       (-1,0,0,32,32,0),(255,0,0,0,8,56),(12345,-1,0,0,64,0),(4660,43981,4,4,8,12)]
for c in cases:
    r=op(*c)
    print(c, "->", r, " f(f)= ", op(r[0],r[1],*c[2:]))
