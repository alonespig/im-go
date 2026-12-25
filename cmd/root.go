// Package cmd wires the command-line interface. Only root and server are
// implemented; configuration comes solely from the repository-root
// config.yaml.
package cmd

import (
	"fmt"
	"os"

	"github.com/spf13/cobra"
)

var rootCmd = &cobra.Command{
	Use:           "goim",
	Short:         "GoIM distributed instant messaging server",
	SilenceUsage:  true,
	SilenceErrors: true,
}

// Execute runs the root command and exits non-zero on failure.
func Execute() {
	if err := rootCmd.Execute(); err != nil {
		fmt.Fprintln(os.Stderr, "goim:", err)
		os.Exit(1)
	}
}
