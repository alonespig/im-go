// Package mapper converts business models to DTOs. Mappers build DTOs only:
// they never touch Gin, the database or expose private ORM fields.
package mapper

import (
	"strconv"

	"goim/internal/api/dto"
	"goim/internal/model"
	"goim/internal/service"
)

// ToUserResponse converts a user model to its public DTO.
func ToUserResponse(user model.User) dto.UserResponse {
	return dto.UserResponse{
		ID:        strconv.FormatUint(user.ID, 10),
		Username:  user.Username,
		Nickname:  user.Nickname,
		AvatarKey: user.AvatarKey,
		Status:    user.Status,
		CreatedAt: user.CreatedAt.UTC(),
		UpdatedAt: user.UpdatedAt.UTC(),
	}
}

// ToUserResponses converts a slice of users, always returning a non-nil slice
// so JSON encodes an empty list as [].
func ToUserResponses(users []model.User) []dto.UserResponse {
	out := make([]dto.UserResponse, 0, len(users))
	for _, u := range users {
		out = append(out, ToUserResponse(u))
	}
	return out
}

// ToLoginResponse converts a login result to its DTO.
func ToLoginResponse(result *service.LoginResult) dto.LoginResponse {
	if result == nil {
		return dto.LoginResponse{}
	}
	resp := dto.LoginResponse{
		AccessToken:  result.AccessToken,
		RefreshToken: result.RefreshToken,
		ExpiresAt:    result.ExpiresAt.UTC(),
	}
	if result.User != nil {
		resp.User = ToUserResponse(*result.User)
	}
	return resp
}

// ToTokenResponse converts a refreshed token pair to its DTO.
func ToTokenResponse(pair *service.TokenPair) dto.TokenResponse {
	if pair == nil {
		return dto.TokenResponse{}
	}
	return dto.TokenResponse{
		AccessToken:  pair.AccessToken,
		RefreshToken: pair.RefreshToken,
		ExpiresAt:    pair.ExpiresAt.UTC(),
	}
}
