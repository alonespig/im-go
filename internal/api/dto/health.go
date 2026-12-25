// Package dto contains request and response payload structures. All IDs and
// sequence numbers crossing the network boundary are decimal strings.
package dto

// HealthStatus is returned by /healthz and /readyz.
type HealthStatus struct {
	Status     string `json:"status"`
	NodeID     string `json:"node_id"`
	InstanceID string `json:"instance_id"`
	Time       string `json:"time"`
}
