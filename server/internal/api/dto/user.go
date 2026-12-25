package dto

import "time"

// UserResponse is the public user profile. IDs are decimal strings and no
// credential or session fields are ever exposed.
type UserResponse struct {
	ID        string    `json:"id"`
	Username  string    `json:"username"`
	Nickname  string    `json:"nickname"`
	AvatarKey *string   `json:"avatar_key"`
	Status    int8      `json:"status"`
	CreatedAt time.Time `json:"created_at"`
	UpdatedAt time.Time `json:"updated_at"`
}
