C     Unformatted sequential files: the bytes of the records, all types,
C     arrays and implied DOs, short and long lists, positioning, RECL=
      PROGRAM UNFORM
      INTEGER*1 B
      INTEGER*2 H(3)
      INTEGER*8 K
      REAL*4 R
      REAL*8 D(2), E(2)
      COMPLEX*8 Z
      COMPLEX*16 W
      LOGICAL*1 L1
      LOGICAL L(2)
      CHARACTER*5 C, S
      CHARACTER*3 T(2)
      INTEGER A(2, 3), G(6)
      DATA A /1, 2, 3, 4, 5, 6/, H /-1, 0, 258/
      DATA T /'abc', 'xyz'/, L /.TRUE., .FALSE./
      B = -2
      K = 5000000000_8
      R = 1.5
      D(1) = -0.1D0
      D(2) = 1D300
      Z = (1.0, -2.0)
      W = (3D0, 4D-5)
      C = 'hello'
      OPEN (10, FILE='one', FORM='UNFORMATTED')
      WRITE (10) B, H, K, L
      WRITE (10) R, D, Z, W
      WRITE (10) C, T, C(2:3), .TRUE., 7, 'lit', C // T(1)
      WRITE (10)
      WRITE (10) ((A(I, J), J = 1, 3), I = 1, 2), A(2, 2), -R
      WRITE (10) A
      CLOSE (10)
      CALL DUMP('one')
C     what was written comes back
      B = 0
      K = 0
      R = 0
      DO 10 I = 1, 3
   10 H(I) = 0
      OPEN (10, FILE='one', FORM='UNFORMATTED', STATUS='OLD')
      READ (10) B, H, K, L1
      PRINT *, B, H, K, L1
      READ (10) R, E, Z, W
      PRINT *, R, E(1) .EQ. D(1), E(2) .EQ. D(2), Z, W
      READ (10) S, T(2), S(1:1)
      PRINT *, S, T
      READ (10)
      READ (10) (G(7 - I), I = 1, 6)
      PRINT *, G
      READ (10, IOSTAT=I) G
      PRINT *, I, G
      READ (10, IOSTAT=I) G
      READ (10, IOSTAT=J) G
      PRINT *, I, J
C     a list that is longer than the record gets what there is
      REWIND 10
      READ (10)
      READ (10)
      READ (10)
      READ (10, IOSTAT=I) N
      PRINT *, I
      READ (10) G
      G(1) = 0
      READ (10, IOSTAT=I) G, N
      PRINT *, I, G(1)
C     BACKSPACE, and a WRITE that ends the file
      BACKSPACE 10
      BACKSPACE 10
      READ (10) I, J
      PRINT *, I, J
      BACKSPACE 10
      WRITE (10) 'end'
      REWIND 10
      N = 0
   20 READ (10, END=30)
      N = N + 1
      GO TO 20
   30 PRINT *, N
      ENDFILE (10, IOSTAT=I)
      BACKSPACE 10
      BACKSPACE 10
      READ (10) C(1:3)
      PRINT *, I, C
C     formatted statements do not fit
      WRITE (10, '(I5)', IOSTAT=I) 1
      READ (10, '(I5)', IOSTAT=J) K
      PRINT *, I, J
      CLOSE (10, STATUS='DELETE')
C     RECL= is a limit
      OPEN (10, FILE='two', FORM='UNFORMATTED', RECL=8)
      WRITE (10, IOSTAT=I) 1, 2
      WRITE (10) 'long'
      REWIND 10
      READ (10, IOSTAT=J) G(1), G(2)
      PRINT *, I, J, G(1), G(2)
      CLOSE (10)
      CALL DUMP('two')
      OPEN (10, FILE='two')
      CLOSE (10, STATUS='DELETE')
      END

C     The bytes of a file, in lines of 24
      SUBROUTINE DUMP(NAME)
      CHARACTER*(*) NAME
      CHARACTER C
      INTEGER*4 IC(24)
      OPEN (20, FILE=NAME, ACCESS='DIRECT', RECL=1)
      N = 0
      I = 0
   10 I = I + 1
      READ (20, REC=I, ERR=20) C
      N = N + 1
      IC(N) = ICHAR(C)
      IF (N .LT. 24) GO TO 10
      WRITE (*, '(1X, 24Z3.2)') IC
      N = 0
      GO TO 10
   20 WRITE (*, '(1X, 24Z3.2)') (IC(J), J = 1, N)
      CLOSE (20)
      END
