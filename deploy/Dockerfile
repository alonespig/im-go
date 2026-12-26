FROM golang:1.26.7-alpine AS build

WORKDIR /src/server
COPY server/go.mod server/go.sum ./
RUN go mod download
COPY server/ ./
RUN CGO_ENABLED=0 GOOS=linux go build -trimpath -ldflags="-s -w" -o /out/goim .

FROM alpine:3.22

RUN adduser -D -H -u 10001 goim
WORKDIR /app
COPY --from=build /out/goim /app/goim
USER 10001:10001
EXPOSE 8080
ENTRYPOINT ["/app/goim"]
CMD ["server"]
