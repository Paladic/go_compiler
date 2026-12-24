package p
func f(x int){
switch x {
case 0,1:
case 2: x++; fallthrough;;
default: fallthrough
case 3: switch {case true: println(x);}
}
}
