      INTEGER I
      REAL X
      CHARACTER*6 C
      LOGICAL L
      DOUBLE PRECISION D
      COMPLEX Z
      COMPLEX*16 W
      INTEGER*1 I1
      I=4HABCD
      X=4HABCD
      C=3HABC
      D=8HABCDEFGH
      PRINT *,I,X,C,D
      D=2HAB
      Z=5HABCDE
      W=9HABCDEFGHI
      PRINT *,D,Z,W
      L=1HA
      I1=2HAB
      PRINT *,L,I1
      L=4HBCDE
      PRINT *,L
      PRINT *,2HAB
      PRINT *,(2HAB)
      PRINT *,4HABCD
      PRINT *,8HABCDEFGH
      PRINT *,1,4HABCD,4HEFGH,5HIJKLM,2,'|',1HA,'|'
      END
