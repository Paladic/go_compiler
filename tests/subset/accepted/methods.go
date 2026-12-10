package main
type Point struct{ X int }
func (p Point) GetX() int {return p.X}
func (p *Point) SetX(x int) {p.X = x}
