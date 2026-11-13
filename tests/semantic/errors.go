package demo

var global int
var global string
var missing MissingType
var undefined = absent

type Bad struct { F int; F string }
type Record struct { Name string }
func (r Record) Name() {}
func (r Record) Repeat() {}
func (r *Record) Repeat() {}
const Overflow uint8 = 256
const A = B
const B = A

func invalid(p int, p int) {
    a := 1
    a := 2
    a, a := 1, 2
    _ = a
    _ = Record{Unknown: "x"}
    var rec Record
    _ = rec.Missing
}
