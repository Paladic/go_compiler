package demo

type Record struct {
    Name string `json:"name"`
    Count int
    Next *Record
}
type Alias = Record
type Distinct Alias
type Reader interface { Read(p []byte) (n int, err error) }
type Buffer [3]byte
type Packet[T any] struct { Value T }
type Registry map[string]*Record
type Callback func(int) string
type Queue chan<- Record

func (r *Record) Update(x, y int, tags ...string) (old int) {
    old = r.Count
    _ = x
    _ = y
    _ = tags
    return
}

func (p Packet[T]) Convert[U any](value U) U { return value }
func identity[T any](x T) T { return x }

func inspect(r Alias, list []int, index int) {
    n := r.Count
    m := int(n)
    a := list[index]
    f := identity[int]
    _ = n
    _ = m
    _ = a
    _ = f
}
