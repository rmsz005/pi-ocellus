// ocellusctl sends one command to ocellus and prints the reply. For testing.
//
//	ocellusctl STATUS
//	ocellusctl SET brightness=0.1
//	ocellusctl STILL /tmp/a.jpg /tmp/a_thumb.jpg 93
//	ocellusctl STREAM 10     # read 10 s of H.264 and print frame stats
package main

import (
	"bufio"
	"encoding/binary"
	"fmt"
	"io"
	"net"
	"os"
	"strconv"
	"strings"
	"time"
)

func main() {
	if len(os.Args) < 2 {
		fmt.Fprintln(os.Stderr, "usage: ocellusctl COMMAND [args...]")
		os.Exit(2)
	}
	conn, err := net.Dial("unix", "/run/ocellus/ocellus.sock")
	if err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}
	defer conn.Close()
	r := bufio.NewReader(conn)

	if os.Args[1] == "STREAM" {
		secs := 10
		if len(os.Args) > 2 {
			secs, _ = strconv.Atoi(os.Args[2])
		}
		fmt.Fprintln(conn, "STREAM")
		line, _ := r.ReadString('\n')
		fmt.Print(line)
		deadline := time.Now().Add(time.Duration(secs) * time.Second)
		var frames, keys, bytes int
		var first, last int64
		hdr := make([]byte, 13)
		start := time.Now()
		for time.Now().Before(deadline) {
			conn.SetReadDeadline(deadline)
			if _, err := io.ReadFull(r, hdr); err != nil {
				break
			}
			n := binary.LittleEndian.Uint32(hdr[0:4])
			ts := int64(binary.LittleEndian.Uint64(hdr[4:12]))
			if _, err := io.CopyN(io.Discard, r, int64(n)); err != nil {
				break
			}
			if frames == 0 {
				first = ts
				fmt.Printf("first frame after %v (keyframe=%v)\n", time.Since(start).Round(time.Millisecond), hdr[12] == 1)
			}
			last = ts
			frames++
			bytes += int(n)
			if hdr[12] == 1 {
				keys++
			}
		}
		dur := float64(last-first) / 1e6
		if dur > 0 {
			fmt.Printf("%d frames (%d keyframes) in %.1fs = %.1f fps, %.2f Mbps\n", frames, keys, dur, float64(frames-1)/dur, float64(bytes)*8/dur/1e6)
		} else {
			fmt.Printf("%d frames\n", frames)
		}
		return
	}

	t0 := time.Now()
	fmt.Fprintln(conn, strings.Join(os.Args[1:], " "))
	conn.SetReadDeadline(time.Now().Add(60 * time.Second))
	line, err := r.ReadString('\n')
	if err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}
	fmt.Printf("%s(%v)\n", line, time.Since(t0).Round(time.Millisecond))
}
